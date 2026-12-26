#pragma once

// Tape machine models: the sound of the tape the reel plays back from. Each model is an original design, voiced after
// a class of machine (wide multitrack, mastering half-inch, quarter-inch, cassette), not after any one product:
//   saturation  soft, slightly lopsided clipping that rounds peaks (more with Drive), with the level put back
//   head bump   a low-frequency lift from the playback head, lower and smaller on faster tape
//   top end     a gentle loss of highs, more on slower and narrower tape
//   wow/flutter slow and fast pitch drift from the transport (a modulated delay of a fraction of a millisecond)
//   hiss        tape noise, only where something is recorded
// The later machines (fine = true) add what the first four leave out: the fall below the head bump and the second,
// smaller contour above it, highs that saturate before the lows do, alias suppression (engine/Adaa.h) and a cleaner
// reading of the moving tape. The first four take none of that path, so songs made with them sound as they always have.
// The colour is applied as the tape plays (takes and files are never changed), so a model can be changed at any
// time, also after recording. Bounces and freezes go through it like the speakers do.
#include "../engine/Adaa.h"
#include <algorithm>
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
        // the later machines only
        bool fine = false;
        float lowHz = 0;                // where the lows fall away under the head bump
        float dipHz = 0, dipDb = 0;     // the second head contour
        float emphHz = 0, emphDb = 0;   // record emphasis, taken back out on playback: highs reach the tape's limit first
        // the nameplate on the machine bar
        const char* format = "";        // tape width and speed
        uint32_t enamel = 0;            // 0xffrrggbb; 0 = the plain bar
    };

    // A session stores its machine by its place in this table, so new machines go at the end.
    inline const std::array<Model, 11>& models()
    {
        static const std::array<Model, 11> m { {
            { "Direct (no tape)", "the takes as they were recorded", 0, 0, 0, 0, 0, 0, 0, 0, 0, -200 },
            { "Broadway 24", "2-inch, 24 tracks, 15 ips: big low end, warm, rounded peaks", 1.0f, 0.08f, 68.0f, 2.5f, 17000.0f, 0.5f, 0.05f, 6.5f, 0.012f, -74.0f },
            { "Meridian Half", "1/2-inch mastering, 30 ips: clear and tight, a touch of glue", 0.6f, 0.04f, 42.0f, 1.4f, 21000.0f, 0.4f, 0.025f, 8.0f, 0.006f, -80.0f },
            { "Coastline Quarter", "1/4-inch, 7.5 ips: thick and soft, a lifted low-mid, darker top", 1.4f, 0.11f, 110.0f, 3.0f, 11500.0f, 0.7f, 0.10f, 5.0f, 0.025f, -66.0f },
            { "Pocket Four", "a cassette four-track: crunchy, wobbly, dark, with hiss", 1.9f, 0.13f, 120.0f, 2.0f, 8000.0f, 1.1f, 0.32f, 9.0f, 0.05f, -56.0f },
            { "Airwave Two", "a radio station's 1/4-inch two-track, 15 ips: open and lively, a gentle lift down low", 1.1f, 0.07f, 62.0f, 1.9f, 20500.0f, 0.7f, 0.060f, 7.2f, 0.0070f, -70.0f,
              true, 27.0f, 135.0f, -0.6f, 4200.0f, 4.5f, "1/4 INCH  TWO TRACK  15 IPS", 0xff7a2d1f },
            { "Glacier 24", "2-inch, 24 tracks, 15 ips: deep, solid lows and smooth, rounded highs", 0.9f, 0.05f, 52.0f, 2.2f, 14500.0f, 0.5f, 0.045f, 6.0f, 0.0050f, -73.0f,
              true, 21.0f, 112.0f, -0.8f, 3600.0f, 5.5f, "2 INCH  24 TRACK  15 IPS", 0xff23464f },
            { "Observatory 24", "2-inch, 24 tracks, 30 ips: clean and wide open, tight lows, quick peaks", 0.65f, 0.03f, 98.0f, 1.3f, 23000.0f, 0.4f, 0.030f, 8.5f, 0.0035f, -78.0f,
              true, 34.0f, 215.0f, -0.5f, 6500.0f, 3.0f, "2 INCH  24 TRACK  30 IPS", 0xff2c3557 },
            { "Everglade 24", "2-inch, 24 tracks, 15 ips: thick, punchy lows, rounded peaks, a little hiss", 1.0f, 0.07f, 60.0f, 2.1f, 16500.0f, 0.6f, 0.050f, 7.0f, 0.0060f, -71.0f,
              true, 27.0f, 128.0f, -0.4f, 4000.0f, 5.0f, "2 INCH  24 TRACK  15 IPS", 0xff36512f },
            { "Harborlight 24", "2-inch, 24 tracks, 30 ips: the cleanest and steadiest, smooth and even", 0.6f, 0.02f, 84.0f, 1.2f, 24500.0f, 0.4f, 0.022f, 9.0f, 0.0025f, -79.0f,
              true, 28.0f, 185.0f, -0.4f, 6200.0f, 3.2f, "2 INCH  24 TRACK  30 IPS", 0xff6b4a1c },
            { "Night Express 24", "2-inch, 24 tracks, 15 ips: lows that reach right down, firm and quick, a clear top", 0.85f, 0.04f, 48.0f, 1.6f, 19000.0f, 0.5f, 0.038f, 7.6f, 0.0045f, -74.0f,
              true, 17.0f, 105.0f, -0.6f, 4600.0f, 4.2f, "2 INCH  24 TRACK  15 IPS", 0xff4f2440 },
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
        void highpass (double sr, double f, double q)
        {
            const double w = 2.0 * kPi * f / sr, al = std::sin (w) / (2.0 * q), c = std::cos (w), a0 = 1 + al;
            b0 = (1 + c) / 2 / a0; b1 = -(1 + c) / a0; b2 = b0; a1 = -2 * c / a0; a2 = (1 - al) / a0;
        }
        // a shelf of -db is the exact inverse of one of +db
        void highShelf (double sr, double f, double db)
        {
            const double A = std::pow (10.0, db / 40.0), w = 2.0 * kPi * f / sr, c = std::cos (w), k = std::sqrt (2.0 * A) * std::sin (w);
            const double a0 = (A + 1) - (A - 1) * c + k;
            b0 = A * ((A + 1) + (A - 1) * c + k) / a0; b1 = -2 * A * ((A - 1) + (A + 1) * c) / a0; b2 = A * ((A + 1) + (A - 1) * c - k) / a0;
            a1 = 2 * ((A - 1) - (A + 1) * c) / a0; a2 = ((A + 1) - (A - 1) * c - k) / a0;
        }
        double run (double x)
        {
            const double y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
            x2 = x1; x1 = x; y2 = y1; y1 = y;
            return y;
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
            if (m.fine) { processFine (x, mask, n, m, driveDb, sr); return; }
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

        // back to silence, as a fresh reel: the delay line, the filters, the hiss and the wow and flutter start again
        // (audio thread; no allocation)
        void reset()
        {
            line.fill (0.0f); w = 0;
            for (auto* b : { &bump, &top, &low, &dip, &emph, &deEmph }) b->reset();
            dc = hissLp = 0; seed = 12345u; wowPhase = flutPhase = 0;
            gain = 0; glide = 0; wander = wanderStep = 0;
            current = -1;   // setup() again at the next block (it also resets the tape curve)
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

        // the later machines
        Biquad low, dip, emph, deEmph;
        ufx::adaa::Shaper<ufx::adaa::Tanh> tapeCurve;
        double gain = 0;                                   // drive into the curve, gliding to its target
        static constexpr int kGlide = 32;
        int glide = 0;
        double wander = 0, wanderStep = 0;                 // how far the tape has strayed, in samples
        static constexpr double kCurveDelay = 0.6;         // samples, at the frequencies that matter for timing

        void processFine (float* x, const uint8_t* mask, int n, const Model& m, float driveDb, double sr)
        {
            const double target = m.saturation * std::pow (10.0, driveDb / 20.0);
            if (gain <= 0) gain = target;
            const double step = (target - gain) / std::max (1, n);
            // the bias leans the curve to one side (even harmonics); what it adds at rest and to the slope is taken off
            const double bias = m.asymmetry, rest = std::tanh (bias), slope = 1.0 - rest * rest;
            const float hiss = std::pow (10.0f, m.hissDb / 20.0f);
            const double twoPi = 2.0 * kPi;
            for (int i = 0; i < n; ++i)
            {
                gain += step;
                double v = emph.run ((double) x[i]);
                v = (tapeCurve.process (gain * v + bias) - rest) / (gain * slope);
                v = deEmph.run (v);
                v = top.run (dip.run (bump.run (low.run (v))));   // the low cut also takes out the DC a leaning curve makes
                line[(size_t) w] = (float) v;
                // the tape's speed wanders a few times a second: worked out every kGlide samples, straight lines between
                if (glide == 0)
                {
                    wowPhase += kGlide * m.wowHz / sr; if (wowPhase >= 1) wowPhase -= 1;
                    flutPhase += kGlide * m.flutterHz / sr; if (flutPhase >= 1) flutPhase -= 1;
                    const double next = (m.wowMs * std::sin (twoPi * wowPhase) + m.flutterMs * std::sin (twoPi * flutPhase + 1.3)) * 0.001 * sr;
                    wanderStep = (next - wander) / kGlide;
                    glide = kGlide;
                }
                --glide;
                wander += wanderStep;
                const double back = base - kCurveDelay + wander;
                // cubic (Catmull-Rom) reading, so the highs don't dull and brighten as the tape wanders
                double rp = (double) w - std::max (2.0, back);
                if (rp < 0) rp += (double) kLine;
                const int i1 = (int) rp;
                const float f = (float) (rp - i1);
                const float p0 = line[(size_t) ((i1 + kLine - 1) % kLine)], p1 = line[(size_t) (i1 % kLine)],
                            p2 = line[(size_t) ((i1 + 1) % kLine)], p3 = line[(size_t) ((i1 + 2) % kLine)];
                float y = p1 + 0.5f * f * (p2 - p0 + f * (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3 + f * (3.0f * (p1 - p2) + p3 - p0)));
                w = (w + 1) % kLine;
                if (mask == nullptr || mask[i])
                {
                    seed = seed * 1664525u + 1013904223u;
                    const float white = (float) ((int32_t) seed) / 2147483648.0f;
                    hissLp += (white - hissLp) * 0.35f;
                    y += hissLp * hiss * 1.6f;
                }
                x[i] = y;
            }
            gain = target;
        }

        void setup (int model, double sr)
        {
            const auto& m = models()[(size_t) model];
            current = model; rate = sr;
            if (m.fine)
            {
                low.highpass (sr, m.lowHz, 0.7);
                dip.peak (sr, m.dipHz, m.dipDb, 1.1);
                emph.highShelf (sr, m.emphHz, m.emphDb);
                deEmph.highShelf (sr, m.emphHz, -m.emphDb);
                for (auto* b : { &low, &dip, &emph, &deEmph }) b->reset();
                tapeCurve.reset (m.asymmetry);
                gain = 0; glide = 0; wander = wanderStep = 0;
            }
            bump.peak (sr, m.bumpHz, m.bumpDb, 0.9);
            top.lowpass (sr, m.topHz, m.fine ? 0.72 : 0.6);
            base = kBaseMs * 0.001 * sr;
            dcCoef = (float) (2.0 * kPi * 8.0 / sr);
        }
    };
}
