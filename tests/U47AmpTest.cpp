// The U47 output stage against the figures published for the microphone, and against what an output stage must never do.
//   U47AmpTest                                    the checks
//   U47AmpTest render in.f32 out.f32 rate drive   stereo float through the stage (for listening clips)
#include "engine/U47Amp.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

using mdaw::u47::Amp;
static int failures = 0;
#define CHECK(cond, ...) do { const bool ok_ = (cond); if (! ok_) ++failures; std::printf (ok_ ? "ok    " : "FAIL  "); std::printf (__VA_ARGS__); std::printf ("\n"); } while (0)

static double dB (double x) { return 20.0 * std::log10 (std::max (x, 1.0e-12)); }

struct Tone { double level[7] {}; double other = 0; };   // harmonics 1 to 6 as amplitudes; the rest as RMS

static Tone tone (double hz, double amp, double drive, double sr = 48000.0)
{
    Amp a; a.prepare (sr);
    const int warm = (int) sr, n = (int) sr;             // whole hertz over one second: exact bins
    std::vector<float> l ((size_t) (warm + n)), r;
    for (size_t i = 0; i < l.size(); ++i) l[i] = (float) (amp * std::sin (mdaw::u47::kTwoPi * hz * (double) i / sr));
    r = l;
    for (int d = 0; d < warm + n; d += 256) a.run (l.data() + d, r.data() + d, std::min (256, warm + n - d), true, drive);
    Tone t; double total = 0;
    for (int i = 0; i < n; ++i) total += (double) l[(size_t) (warm + i)] * l[(size_t) (warm + i)];
    double mean = 0; for (int i = 0; i < n; ++i) mean += l[(size_t) (warm + i)]; mean /= n;
    double rest = total / n - mean * mean;
    for (int h = 1; h <= 6 && h * hz < sr / 2; ++h)
    {
        double c = 0, s = 0;
        for (int i = 0; i < n; ++i) { const double p = mdaw::u47::kTwoPi * std::fmod (h * hz * i, sr) / sr; c += l[(size_t) (warm + i)] * std::cos (p); s += l[(size_t) (warm + i)] * std::sin (p); }
        t.level[h] = 2.0 * std::sqrt (c * c + s * s) / n;
        rest -= 0.5 * t.level[h] * t.level[h];
    }
    t.other = std::sqrt (std::max (0.0, rest));
    return t;
}
static double pct (const Tone& t, int h) { return 100.0 * t.level[h] / t.level[1]; }
static double thd (const Tone& t) { double s = 0; for (int h = 2; h <= 6; ++h) s += t.level[h] * t.level[h]; return 100.0 * std::sqrt (s) / t.level[1]; }

int main (int argc, char** argv)
{
    if (argc == 6 && std::strcmp (argv[1], "render") == 0)
    {
        FILE* f = std::fopen (argv[2], "rb"); if (! f) return 1;
        std::vector<float> l, r; float x[2];
        while (std::fread (x, sizeof (float), 2, f) == 2) { l.push_back (x[0]); r.push_back (x[1]); }
        std::fclose (f);
        Amp a; a.prepare (std::atof (argv[4]));
        for (size_t d = 0; d < l.size(); d += 256) a.run (l.data() + d, r.data() + d, (int) std::min<size_t> (256, l.size() - d), true, std::atof (argv[5]));
        f = std::fopen (argv[3], "wb"); if (! f) return 1;
        for (size_t i = 0; i < l.size(); ++i) { x[0] = l[i]; x[1] = r[i]; std::fwrite (x, sizeof (float), 2, f); }
        return std::fclose (f) == 0 ? 0 : 1;
    }

    using namespace mdaw::u47;
    const double ref = std::sqrt (2.0) * std::pow (10.0, -18.0 / 20.0);   // a sine at -18 dBFS RMS: 110 dB at the microphone
    std::printf ("tube gain %.1f, full scale is %.2f V on the grid\n", stageGain(), capsuleVolts());

    const Tone at110 = tone (1000, ref, 0);
    CHECK (thd (at110) < 0.8, "110 dB: %.2f%% distortion (published: under 0.8%%), 2nd %.2f%%, 3rd %.3f%%", thd (at110), pct (at110, 2), pct (at110, 3));
    CHECK (std::abs (dB (at110.level[1] / ref)) < 0.1, "as loud out as in: %+.2f dB", dB (at110.level[1] / ref));
    for (double d : { 0.0, 6.0, 12.0, 18.0 })
    {
        const Tone a = tone (1000, ref, d), b = tone (1000, 0.7, d);
        std::printf ("      drive %+3.0f  mix level: %+.2f dB, 2nd %.2f%% 3rd %.2f%%   peaks at -3 dBFS: %+.2f dB, 2nd %.2f%% 3rd %.2f%% 4th %.2f%%\n",
                     d, dB (a.level[1] / ref), pct (a, 2), pct (a, 3), dB (b.level[1] / 0.7), pct (b, 2), pct (b, 3), pct (b, 4));
    }

    const double mid = tone (1000, 0.01, 0).level[1];
    for (double hz : { 20.0, 30.0, 40.0, 60.0, 100.0, 5000.0, 10000.0, 15000.0, 20000.0 })
        std::printf ("      %5.0f Hz %+.2f dB\n", hz, dB (tone (hz, 0.01, 0).level[1] / mid));
    CHECK (std::abs (dB (tone (40, 0.01, 0).level[1] / mid)) < 1.0, "40 Hz within 1 dB (0.5 of it is the transformer's own allowance, the rest the capsule)");
    CHECK (std::abs (dB (tone (20000, 0.01, 0).level[1] / mid)) < 0.5, "20 kHz within 0.5 dB");

    for (double d : { 0.0, 6.0, 12.0 }) std::printf ("      40 Hz at -3 dBFS, drive %+3.0f: 3rd %.2f%%\n", d, pct (tone (40, 0.7, d), 3));

    // aliasing: a loud 5 kHz tone, pushed. Harmonics 2 to 4 are in band; everything else has folded
    const Tone fold = tone (5003, 0.7, 6);
    CHECK (dB (fold.other / fold.level[1]) < -60, "aliasing of a loud 5 kHz tone at +6: %.0f dB", dB (fold.other / fold.level[1]));

    // off is a plain wire, on and off again without a click, and rubbish in does not stay in
    std::mt19937 gen (1); std::uniform_real_distribution<float> u (-1.0f, 1.0f);
    for (double sr : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        Amp a; a.prepare (sr);
        std::vector<float> l (4096), r (4096); for (auto& v : l) v = u (gen); r = l; auto keep = l;
        a.run (l.data(), r.data(), 4096, false, 0); CHECK (l == keep && r == keep, "%.0f: off changes nothing", sr);
        float step = 0, last = 0, peak = 0; double ph = 0;
        for (int b = 0; b < (int) (sr / 64); ++b)
        {
            float x[64], y[64]; for (int i = 0; i < 64; ++i) { x[i] = y[i] = 0.25f * (float) std::sin (ph); ph += kTwoPi * 100.0 / sr; }
            const bool on = (b / 100) % 2 == 1; a.run (x, y, 64, on, b % 7 < 3 ? 0.0 : 12.0);
            for (float v : x) { step = std::max (step, std::abs (v - last)); last = v; peak = std::max (peak, std::abs (v)); }
        }
        CHECK (step < 1.6f * 0.25f * (float) (kTwoPi * 100.0 / sr) && peak < 0.5f, "%.0f: switching and moving the drive does not click (steepest step %.2f of the tone's own, peak %.2f)", sr, step / (0.25 * kTwoPi * 100.0 / sr), peak);
        for (auto& v : l) v = 10.0f * u (gen);
        l[5] = NAN; l[9] = INFINITY; r = l;
        bool fine = true; float worst = 0;
        for (int b = 0; b < 40; ++b) { a.run (l.data(), r.data(), 4096, true, 24.0); for (float v : l) { fine = fine && std::isfinite (v); worst = std::max (worst, std::abs (v)); } for (auto& v : l) v = 10.0f * u (gen); r = l; }
        CHECK (fine && worst < 16.0f, "%.0f: +20 dBFS noise at full drive stays finite (peak %.1f)", sr, worst);
        std::fill (l.begin(), l.end(), 0.0f); r = l;
        for (int b = 0; b < (int) (2 * sr / 4096); ++b) { std::fill (l.begin(), l.end(), 0.0f); r = l; a.run (l.data(), r.data(), 4096, true, 24.0); }
        CHECK (std::abs (l.back()) < 1.0e-4f, "%.0f: falls silent afterwards (%.1e)", sr, std::abs (l.back()));
    }

    // mix: left out it is 1; 0 is the dry sound; halfway does not comb, and in the lowest octave only dips a little, because the
    // capsule and the coupling capacitor turn the phase there, as blending the real microphone would; turning it does not click
    {
        auto play = [&] (double hz, double mix, bool give)
        {
            Amp a; a.prepare (48000); std::vector<float> x (48000), y; for (size_t i = 0; i < x.size(); ++i) x[i] = 0.05f * (float) std::sin (kTwoPi * hz * (double) i / 48000.0); y = x;
            for (int d = 0; d < 48000; d += 240) { if (give) a.run (x.data() + d, y.data() + d, 240, true, 3.0, mix); else a.run (x.data() + d, y.data() + d, 240, true, 3.0); }
            return x;
        };
        auto rms = [] (const std::vector<float>& x) { double s = 0; for (size_t i = 24000; i < x.size(); ++i) s += (double) x[i] * x[i]; return std::sqrt (s / 24000.0); };
        CHECK (play (100, 1.0, true) == play (100, 1.0, false), "mix 1 is exactly the stage without a mix");
        double worst = 0, low = 0; for (double hz : { 20.0, 30.0, 40.0, 60.0, 100.0, 1000.0, 5000.0, 10000.0, 15000.0, 20000.0 }) { const double g = dB (rms (play (hz, 0.5, true)) / (0.05 / std::sqrt (2.0))); std::printf ("      mix at half, %5.0f Hz %+.2f dB\n", hz, g); double& w = hz < 100.0 ? low : worst; if (hz >= 40.0) w = std::max (w, std::abs (g)); }
        CHECK (worst < 0.15 && low < 0.7, "mix at half: within %.2f dB from 100 Hz to 20 kHz, %.2f dB down to 40 Hz", worst, low);
        const auto none = play (1000, 0.0, true); double off = 0; for (size_t i = 24000; i < none.size(); ++i) { const double t = (double) i - 0.6; off = std::max (off, std::abs (none[i] - 0.05 * std::sin (kTwoPi * 1000.0 * t / 48000.0))); }
        CHECK (off < 0.0005, "mix 0 is the dry sound, about 0.6 samples later (largest difference %.5f of 0.05)", off);
        Amp a; a.prepare (48000); double ph = 0; float last = 0, step = 0;
        for (int b = 0; b < 700; ++b) { float x[64], y[64]; for (int i = 0; i < 64; ++i) { x[i] = y[i] = 0.25f * (float) std::sin (ph); ph += kTwoPi * 100.0 / 48000.0; } a.run (x, y, 64, true, 6.0, b % 40 < 20 ? 0.0 : 1.0); for (float v : x) { step = std::max (step, std::abs (v - last)); last = v; } }
        CHECK (step < 1.6 * 0.25 * kTwoPi * 100.0 / 48000.0, "turning the mix does not click (steepest step %.2f of the tone's own)", step / (0.25 * kTwoPi * 100.0 / 48000.0));
    }

    Amp a; a.prepare (48000); std::vector<float> l (48000), r (48000); for (auto& v : l) v = 0.3f * u (gen); r = l;
    const auto t0 = std::chrono::steady_clock::now();
    for (int k = 0; k < 10; ++k) for (int d = 0; d < 48000; d += 250) a.run (l.data() + d, r.data() + d, 250, true, 0);
    std::printf ("      cost: %.2f%% of one core at 48k\n", 100.0 * std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count() / 10.0);
    std::printf (failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
