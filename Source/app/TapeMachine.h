#pragma once

// Tape machine models: the sound of the tape the reel plays back from. Each model is an original design, voiced after
// a class of machine (wide multitrack, mastering half-inch, quarter-inch, cassette), not after any one product:
//   saturation  soft, slightly lopsided clipping that rounds peaks (more with Drive), with the level put back
//   head bump   a low-frequency lift from the playback head, lower and smaller on faster tape
//   top end     a gentle loss of highs, more on slower and narrower tape
//   wow/flutter slow and fast pitch drift from the transport (a modulated delay of a fraction of a millisecond)
//   hiss        tape noise, only where something is recorded
// The colour is applied as the tape plays (takes and files are never changed), so a model can be changed at any
// time, also after recording. Bounces and freezes go through it like the speakers do.
#include <atomic>
#include <cmath>
#include <array>
#include <cstdint>
#include <cstring>
#include <vector>

namespace tape
{
    constexpr double kPi = 3.14159265358979323846;

    struct Model
    {
        const char* name;
        const char* about;
        float saturation;    // how hard the tape is driven at 0 dB of Drive (1 = moderate)
        float asymmetry;     // even-harmonic lean
        float bumpHz, bumpDb;
        float topHz;         // where the highs start to fall away
        float wowHz, wowMs, flutterHz, flutterMs;
        float hissDb;        // noise floor, dBFS
    };

    inline const std::array<Model, 5>& models()
    {
        static const std::array<Model, 5> m { {
            { "Direct (no tape)", "the takes as they were recorded", 0, 0, 0, 0, 0, 0, 0, 0, 0, -200 },
            { "Broadway 24", "2-inch, 24 tracks, 15 ips: big low end, warm, rounded peaks", 1.0f, 0.08f, 68.0f, 2.5f, 17000.0f, 0.5f, 0.05f, 6.5f, 0.012f, -74.0f },
            { "Meridian Half", "1/2-inch mastering, 30 ips: clear and tight, a touch of glue", 0.6f, 0.04f, 42.0f, 1.4f, 21000.0f, 0.4f, 0.025f, 8.0f, 0.006f, -80.0f },
            { "Coastline Quarter", "1/4-inch, 7.5 ips: thick and soft, a lifted low-mid, darker top", 1.4f, 0.11f, 110.0f, 3.0f, 11500.0f, 0.7f, 0.10f, 5.0f, 0.025f, -66.0f },
            { "Pocket Four", "a cassette four-track: crunchy, wobbly, dark, with hiss", 1.9f, 0.13f, 120.0f, 2.0f, 8000.0f, 1.1f, 0.32f, 9.0f, 0.05f, -56.0f },
        } };
        return m;
    }

    // a biquad (RBJ cookbook), direct form I
    struct Biquad
    {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, x1 = 0, x2 = 0, y1 = 0, y2 = 0;
        void peak (double sr, double f, double db, double q)
        {
            const double A = std::pow (10.0, db / 40.0), w = 2.0 * kPi * f / sr, al = std::sin (w) / (2.0 * q), c = std::cos (w);
            const double a0 = 1 + al / A;
            b0 = (1 + al * A) / a0; b1 = -2 * c / a0; b2 = (1 - al * A) / a0; a1 = -2 * c / a0; a2 = (1 - al / A) / a0;
        }
        void lowpass (double sr, double f, double q)
        {
            f = std::min (f, sr * 0.45);
            const double w = 2.0 * kPi * f / sr, al = std::sin (w) / (2.0 * q), c = std::cos (w), a0 = 1 + al;
            b0 = (1 - c) / 2 / a0; b1 = (1 - c) / a0; b2 = b0; a1 = -2 * c / a0; a2 = (1 - al) / a0;
        }
        float run (float x)
        {
            const double y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
            x2 = x1; x1 = x; y2 = y1; y1 = y;
            return (float) y;
        }
        void reset() { x1 = x2 = y1 = y2 = 0; }
    };

    // one track's tape: call process() on the playback signal (audio thread; no allocation after prepare)
    class Colour
    {
    public:
        // mask: per sample, whether a take is under the head there (hiss only there); may be null (all tape)
        void process (float* x, const uint8_t* mask, int n, int model, float driveDb, double sr)
        {
            if (model <= 0 || model >= (int) models().size()) { current = 0; return; }
            const auto& m = models()[(size_t) model];
            if (model != current || sr != rate) setup (model, sr);
            const float g = m.saturation * std::pow (10.0f, driveDb / 20.0f);
            const float hiss = std::pow (10.0f, m.hissDb / 20.0f);
            const double twoPi = 2.0 * kPi;
            for (int i = 0; i < n; ++i)
            {
                float v = x[i];
                // saturation, lopsided a little, then the DC it makes taken back out
                if (g > 0)
                {
                    v = std::tanh (g * (v + m.asymmetry * v * v)) / g;   // unity for quiet signals, peaks rounded off
                    dc += (v - dc) * dcCoef;
                    v -= dc;
                }
                v = bump.run (v);
                v = top.run (v);
                // wow and flutter: read the delay line a wandering fraction of a millisecond back
                line[(size_t) w] = v;
                wowPhase += m.wowHz / sr; if (wowPhase >= 1) wowPhase -= 1;
                flutPhase += m.flutterHz / sr; if (flutPhase >= 1) flutPhase -= 1;
                const double drift = (m.wowMs * std::sin (twoPi * wowPhase) + m.flutterMs * std::sin (twoPi * flutPhase + 1.3)) * 0.001 * sr;
                const double back = base + drift;
                double rp = (double) w - back;
                while (rp < 0) rp += (double) kLine;
                const int i0 = (int) rp, i1 = (i0 + 1) % kLine;
                const float f = (float) (rp - i0);
                v = line[(size_t) i0] * (1.0f - f) + line[(size_t) i1] * f;
                w = (w + 1) % kLine;
                // hiss, a little darker than white
                if (mask == nullptr || mask[i])
                {
                    seed = seed * 1664525u + 1013904223u;
                    const float white = (float) ((int32_t) seed) / 2147483648.0f;
                    hissLp += (white - hissLp) * 0.35f;
                    v += hissLp * hiss * 1.6f;
                }
                x[i] = v;
            }
        }

        // what the delay line adds, so the console can keep the tape in time (samples)
        static int latency (double sr) { return (int) (kBaseMs * 0.001 * sr); }

    private:
        static constexpr int kLine = 4096;
        static constexpr double kBaseMs = 0.5;
        int current = -1;
        double rate = 0;
        Biquad bump, top;
        std::array<float, kLine> line {};
        int w = 0;
        double base = 0, wowPhase = 0, flutPhase = 0;
        float dc = 0, dcCoef = 0, hissLp = 0;
        uint32_t seed = 12345u;

        void setup (int model, double sr)
        {
            const auto& m = models()[(size_t) model];
            current = model; rate = sr;
            bump.peak (sr, m.bumpHz, m.bumpDb, 0.9);
            top.lowpass (sr, m.topHz, 0.6);
            base = kBaseMs * 0.001 * sr;
            dcCoef = (float) (2.0 * kPi * 8.0 / sr);
        }
    };
}
