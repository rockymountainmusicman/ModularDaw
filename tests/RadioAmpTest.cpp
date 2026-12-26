// The Telefunken radio amplifier (RadioAmp.h): off is a plain wire, on keeps the level, odd harmonics lead, and nothing runs away
#include "../Source/engine/RadioAmp.h"
#include <chrono>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <vector>
using namespace mdaw::radioamp;

static int failures = 0;
#define CHECK(ok, ...) do { const bool good = (ok); std::printf (good ? "ok    " : "FAIL  "); std::printf (__VA_ARGS__); std::printf ("\n"); if (! good) ++failures; } while (0)

static constexpr double pi = 3.14159265358979323846;
static std::vector<float> tone (double rate, double f, double db, double drive, bool pocket = false)
{
    const int n = (int) rate; StereoRadioAmp s; s.prepare (rate, pocket);
    std::vector<float> l ((size_t) (2 * n)), r;
    for (int i = 0; i < 2 * n; ++i) l[(size_t) i] = (float) (std::pow (10.0, db / 20.0) * std::sin (2.0 * pi * f * i / rate));
    r = l;
    for (int i = 0; i < 2 * n; i += 256) s.run (l.data() + i, r.data() + i, std::min (256, 2 * n - i), true, drive);
    return { l.begin() + n, l.end() };   // the second second, settled
}
static double at (const std::vector<float>& y, double rate, double f)   // dBFS at one frequency
{
    std::complex<double> z = 0; for (size_t i = 0; i < y.size(); ++i) z += (double) y[i] * std::polar (1.0, -2.0 * pi * f * (double) i / rate);
    return 20.0 * std::log10 (2.0 * std::abs (z) / (double) y.size() + 1.0e-12);
}

int main()
{
    for (double rate : { 44100.0, 48000.0, 96000.0 })
    {
        const auto y = tone (rate, 1000, -10, 0);
        CHECK (std::abs (at (y, rate, 1000) + 10.0) < 0.5, "%g Hz: a tone keeps its level (%.2f dBFS from -10)", rate, at (y, rate, 1000));
        CHECK (std::abs (at (tone (rate, 40, -10, 0), rate, 40) - at (y, rate, 1000)) < 0.3 && std::abs (at (tone (rate, 15000, -10, 0), rate, 15000) - at (y, rate, 1000)) < 0.6, "%g Hz: 40 Hz to 15 kHz stay level", rate);
        const auto p = tone (rate, 1000, -3, 12);
        CHECK (at (p, rate, 3000) > at (p, rate, 2000) + 15.0, "%g Hz: pushed, the third (%.0f) leads the second (%.0f)", rate, at (p, rate, 3000), at (p, rate, 2000));
    }
    {
        // 7 kHz pushed hard: only its third harmonic, 21 kHz, fits below the top. What folds back must stay low
        for (double drive : { 0.0, 12.0, 18.0 })
        {
            const auto y = tone (48000, 7000, -6, drive); double worst = -200;
            for (int f = 100; f < 20000; f += 100) if (f != 7000 && f != 14000) worst = std::max (worst, at (y, 48000, f));
            CHECK (worst < (drive < 1.0 ? -80.0 : -55.0), "drive %g: folded tones stay low (%.0f dBFS)", drive, worst);
        }
    }
    {
        StereoRadioAmp s; s.prepare (48000); std::vector<float> l (4096), r; for (size_t i = 0; i < l.size(); ++i) l[i] = 0.3f * (float) std::sin (0.05 * (double) i);
        r = l; const auto was = l; s.run (l.data(), r.data(), 4096, false, 12);
        CHECK (l == was && r == was, "off is a plain wire");
        std::vector<float> all, a (64), b; float jump = 0; int at_ = 0;
        for (int k = 0; k < 600; ++k) { for (auto& x : a) x = 0.3f * (float) std::sin (0.05 * at_++); b = a; s.run (a.data(), b.data(), 64, k >= 100 && k < 400, 6); all.insert (all.end(), a.begin(), a.end()); }
        for (size_t i = 1; i < all.size(); ++i) jump = std::max (jump, std::abs (all[i] - all[i - 1]));
        CHECK (jump < 0.03f, "switching does not click (largest step %.4f, the tone's own is 0.0150)", jump);
    }
    {
        StereoRadioAmp s; s.prepare (44100); std::vector<float> l (441000), r (441000); std::uint32_t q = 1; bool finite = true; float peak = 0;
        for (size_t i = 0; i < l.size(); ++i) { q = q * 1664525u + 1013904223u; l[i] = (float) ((double) q / 2147483648.0 - 1.0) * (i / 44100 % 2 ? 8.0f : 1.0f); r[i] = i % 9000 == 0 ? NAN : (i / 50 % 2 ? 4.0f : -4.0f); }
        const auto t = std::chrono::steady_clock::now(); s.run (l.data(), r.data(), 441000, true, 18);
        const double ms = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t).count();
        for (size_t i = 0; i < l.size(); ++i) { finite = finite && std::isfinite (l[i]) && std::isfinite (r[i]); if (i > 4000) peak = std::max ({ peak, std::abs (l[i]), std::abs (r[i]) }); }
        CHECK (finite && peak < 1.5f, "far too loud noise, square waves and bad samples: finite, peak %.2f", peak);
        CHECK (s.side (0).worst < 24 && s.side (1).worst < 24, "every sample was solved (at most %d rounds)", std::max (s.side (0).worst, s.side (1).worst));
        std::printf ("10 s of the worst case took %.0f ms\n", ms);
        std::vector<float> z (88200), y (88200); s.run (z.data(), y.data(), 88200, true, 18); s.run (z.data(), y.data(), 0, true, 18);
        CHECK (std::abs (z.back()) < 1.0e-4f, "after the music, silence (%g)", (double) z.back());
    }
    std::printf (failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
