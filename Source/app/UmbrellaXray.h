#pragma once

// TheUmbrella's X-ray: several recordings of the same test signal (mics on one amp, or whole captures) laid over each
// other. No window and no audio device here (tests/UmbrellaTest.cpp).
//   Layer    one recording, with its own delay already out (analyse()), and how much later than the first mic it was
//   XRay     how each layer sits against the first: time to a fraction of a sample, and polarity. From the same numbers,
//            what they share, what each adds, how alike two of them are, and how they sum, as fast as a slider moves
//   mix      the layers summed into the one mono recording a NAM is trained on
//   ring     eight spots around one amp, and what each gives to the left and the right of a matched pair of recordings
//
// Two mics on one amp hear the same sound through two linear paths, however hard the amp distorts. So the phase between
// them across the whole range says how far apart they are, and that is what is measured, not the loudest cycle, which
// can match a cycle too early or upside down.
#include "UmbrellaSignal.h"
#include <complex>

namespace umbrella
{
    struct Layer
    {
        juce::String name;
        Mono audio;                 // lined up with the test signal by itself, from `start` seconds into it
        double start = 0;
        int late = 0;               // samples later than the first mic of its pass, taken out of `audio`
        bool timed = false;         // `late` is a real distance: it was recorded together with the first layer
        int spot = -1;              // where it stood on the ring, or -1
        std::vector<Check> trouble; // its checks that weren't good
    };
    using Layers = std::vector<std::shared_ptr<const Layer>>;

    struct LayerSetting
    {
        bool on = true, flip = false;   // flip: turned over by hand, on top of what was measured
        double nudge = 0;               // samples, later is positive
        float levelDb = 0;              // on top of the loudness match
        double apart = 0;               // how much of its real distance is put back once it is lined up: 0 none, 1 all of it
    };

    inline constexpr int kMaxLayers = 8;

    // Eight spots around an amp, an eighth of a turn apart, counted from the front and clockwise as seen from above.
    // Left and right are as you face the amp.
    namespace ring
    {
        inline constexpr int kSpots = 8;
        inline constexpr std::array<const char*, kSpots> names { "Front", "Front left", "Left", "Back left", "Back", "Back right", "Right", "Front right" };
        // the spot of a mic in a pass, for 1, 2, 4 or 8 mics: spread evenly, then all of them move on by one
        inline int spotOf (int mic, int pass, int mics) { return pass + mic * (kSpots / mics); }
        // what a spot gives to each side, equally loud wherever it is: front and back go to both, the rest to their own side
        struct Sides { float left, right; };
        inline Sides sidesOf (int spot)
        {
            const double pan = spot < 0 ? 0.0 : -std::sin (spot * juce::MathConstants<double>::twoPi / kSpots), a = (pan + 1.0) * juce::MathConstants<double>::pi / 4.0;
            return { (float) std::max (0.0, std::cos (a)), (float) std::max (0.0, std::sin (a)) };
        }
    }

    // a delay of any size, whole or not, negative for earlier. A long windowed sinc between the samples.
    inline Mono shifted (const Mono& v, double delay)
    {
        Mono out (v.size(), 0.0f);
        const long whole = (long) std::floor (delay);
        const double part = delay - (double) whole;
        constexpr int half = 32;
        std::array<double, 2 * half> k {};
        for (int i = 0; i < 2 * half; ++i)   // taps at -half+1 .. half around the read point
        {
            const double x = (double) (i - half + 1) - (1.0 - part), pi = juce::MathConstants<double>::pi;
            const double w = 0.42 + 0.5 * std::cos (pi * x / half) + 0.08 * std::cos (2 * pi * x / half);
            k[(size_t) i] = std::abs (x) >= half ? 0.0 : (std::abs (x) < 1e-12 ? 1.0 : std::sin (pi * x) / (pi * x)) * w;
        }
        const long n = (long) v.size();
        for (long o = 0; o < n; ++o)
        {
            const long c = o - whole - 1;   // reads at c + (1 - part)
            if (part == 0.0) { if (c + 1 >= 0 && c + 1 < n) out[(size_t) o] = v[(size_t) (c + 1)]; continue; }
            double s = 0;
            for (int i = 0; i < 2 * half; ++i) if (const long j = c + i - half + 1; j >= 0 && j < n) s += v[(size_t) j] * k[(size_t) i];
            out[(size_t) o] = (float) s;
        }
        return out;
    }

    class XRay
    {
    public:
        struct Fit
        {
            double lag = 0;         // samples later than the first layer, on top of Layer::late
            bool inverted = false;
            float sure = 1;         // 0 to 1: how much of the two sounds is the same sound at all
            bool found = true;      // false: too different to line up, so it is left where it was
        };

        static constexpr int kPoints = 180;
        static constexpr double kLow = 40.0, kHigh = 16000.0;
        using Curve = std::array<float, kPoints>;   // dB
        static double hz (int point) { return kLow * std::pow (kHigh / kLow, (double) point / (kPoints - 1)); }

        XRay() = default;
        // any thread. `signal` is the whole test signal.
        XRay (const Mono& signal, const Layers& in) : layers (in)
        {
            const size_t n = layers.size();
            juce::dsp::FFT fft (kOrder);
            std::vector<float> window ((size_t) kSize), buf ((size_t) kSize * 2);
            for (int i = 0; i < kSize; ++i) window[(size_t) i] = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) kSize);
            auto spectrum = [&] (const Mono& v, long from, std::vector<std::complex<float>>& out)
            {
                std::fill (buf.begin(), buf.end(), 0.0f);
                for (int i = 0; i < kSize; ++i) if (const long j = from + i; j >= 0 && j < (long) v.size()) buf[(size_t) i] = v[(size_t) j] * window[(size_t) i];
                fft.performRealOnlyForwardTransform (buf.data(), true);
                out.resize ((size_t) kBins);
                for (int k = 0; k < kBins; ++k) out[(size_t) k] = { buf[(size_t) (2 * k)], buf[(size_t) (2 * k + 1)] };
            };
            sent.assign ((size_t) kBins, 1.0e-12);
            cross.assign (n * n, std::vector<std::complex<double>> ((size_t) kBins));
            std::vector<std::vector<std::complex<float>>> x (n);
            std::vector<std::complex<float>> s;
            // the blips, chirps, noise and first playing: the same passage in a quick check and in a whole capture
            for (long p = (long) at (kFrom); p + kSize <= (long) at (kTo); p += kSize / 2)
            {
                spectrum (signal, p, s);
                for (size_t i = 0; i < n; ++i) spectrum (layers[i]->audio, p - (long) at (layers[i]->start), x[i]);
                for (int k = 0; k < kBins; ++k)
                {
                    const auto u = (size_t) k;
                    sent[u] += std::norm (s[u]);
                    for (size_t i = 0; i < n; ++i) for (size_t j = i; j < n; ++j) cross[i * n + j][u] += std::complex<double> (std::conj (x[i][u]) * x[j][u]);
                }
            }
            for (size_t i = 0; i < n; ++i) for (size_t j = 0; j < i; ++j) for (size_t k = 0; k < (size_t) kBins; ++k) cross[i * n + j][k] = std::conj (cross[j * n + i][k]);
            for (size_t i = 0; i < n; ++i) { fits.push_back (i == 0 ? Fit {} : fit (i)); gains.push_back (1.0f); }
            for (size_t i = 0; i < n; ++i)   // level with each other on average from 100 Hz to 5 kHz, so a peak or a cut stands out as one
            {
                const auto c = own (i);
                double e = 0; int m = 0;
                for (int p = 0; p < kPoints; ++p) if (hz (p) >= 100 && hz (p) <= 5000) { e += c[(size_t) p]; ++m; }
                gains[i] = (float) std::pow (10.0, -e / m / 20.0);
            }
            // what each made of the first blip, for the picture of the timing
            for (auto& l : layers)
            {
                const long from = (long) at (10.5) - (long) at (l->start) - kBlipLead;
                Mono b ((size_t) kBlipLength, 0.0f);
                for (long i = 0; i < kBlipLength; ++i) if (from + i >= 0 && from + i < (long) l->audio.size()) b[(size_t) i] = l->audio[(size_t) (from + i)];
                if (const float top = peakOf (b); top > 0) for (auto& v : b) v /= top;
                blips.push_back (std::move (b));
            }
        }

        size_t size() const { return layers.size(); }
        const Layers& all() const { return layers; }
        const Fit& fitOf (size_t i) const { return fits[i]; }

        // how long a layer has to be delayed in the sum: lined up (and moved apart again by as much as was asked), or as the mics heard it
        double delayOf (size_t i, const LayerSetting& s, bool linedUp) const
        {
            if (! linedUp) return (double) layers[i]->late;
            return s.nudge - fits[i].lag + (layers[i]->timed && fits[i].found ? s.apart * lateness (i) : 0.0);
        }
        double signOf (size_t i, const LayerSetting& s, bool linedUp) const { return linedUp && (fits[i].inverted != s.flip) ? -1.0 : 1.0; }
        double gainOf (size_t i, const LayerSetting& s) const { return s.on ? gains[i] * std::pow (10.0, s.levelDb / 20.0) : 0.0; }
        // how much later than the first layer the mic heard it, in samples
        double lateness (size_t i) const { return (double) layers[i]->late + fits[i].lag; }

        // a layer by itself against the test signal, at its matched loudness and its level
        Curve curve (size_t i, const LayerSetting& s) const
        {
            auto c = own (i);
            const float g = toDb (gains[i]) + s.levelDb;
            for (auto& v : c) v += g;
            return c;
        }

        // the sum of the layers that are on, on a scale where layers in perfect step come out as loud as one
        Curve together (const std::vector<LayerSetting>& set, bool linedUp) const
        {
            const size_t n = size();
            double all = 0;
            for (size_t i = 0; i < n; ++i) if (set[i].on) all += std::pow (10.0, set[i].levelDb / 20.0);   // the loudness match isn't counted: it only brings them to the same scale
            return smooth ([&] (size_t k)
            {
                double e = 0;
                for (size_t i = 0; i < n; ++i) for (size_t j = i; j < n; ++j) e += (i == j ? 1.0 : 2.0) * gainOf (i, set[i]) * gainOf (j, set[j]) * pair (i, j, k, set, linedUp);
                return std::max (0.0, e) / std::max (1e-12, all * all);
            });
        }

        // Where the layers pile up. Sounds that agree add up to more than their energy (eight that agree fully, 9 dB more),
        // and mics agree most in the lows, so a blend grows thick there. This is what to take out, in dB and never above 0,
        // to have every range build up as little as the ones that do so least. An even build-up is only loudness, and
        // cancellations aren't filled in. `twoSides`: for a ring's left and right, one answer for both, so they keep their balance.
        Curve pileUp (const std::vector<LayerSetting>& set, bool twoSides) const
        {
            Curve c; c.fill (0.0f);
            const size_t n = size();
            std::vector<size_t> on; for (size_t i = 0; i < n; ++i) if (set[i].on) on.push_back (i);
            if (on.size() < 2) return c;
            auto weight = [&] (size_t i, size_t j)
            {
                if (! twoSides) return 1.0;
                const auto a = ring::sidesOf (layers[i]->spot), b = ring::sidesOf (layers[j]->spot);
                return (double) (a.left * b.left + a.right * b.right);
            };
            std::vector<double> sum ((size_t) kBins, 0.0), apart ((size_t) kBins, 0.0);
            for (size_t a = 0; a < on.size(); ++a) for (size_t b = a; b < on.size(); ++b)
            {
                const size_t i = on[a], j = on[b];
                const double g = gainOf (i, set[i]) * gainOf (j, set[j]) * weight (i, j) * (a == b ? 1.0 : 2.0);
                for (size_t k = 1; k < (size_t) kBins; ++k) { const double e = g * pair (i, j, k, set, true); sum[k] += e; if (a == b) apart[k] += e; }
            }
            std::vector<float> usual;
            for (int p = 0; p < kPoints; ++p)   // over a third of an octave
            {
                const double f = hz (p);
                const int lo = bin (f * 0.891), hi = std::max (lo + 2, bin (f * 1.122));
                double s = 0, e = 0;
                for (int k = lo; k <= std::min (hi, kBins - 1); ++k) { s += sum[(size_t) k]; e += apart[(size_t) k]; }
                c[(size_t) p] = (float) (10.0 * std::log10 (std::max (1e-12, s) / std::max (1e-12, e)));
                if (f >= 100 && f <= 6000) usual.push_back (c[(size_t) p]);
            }
            std::sort (usual.begin(), usual.end());
            const float least = std::max (0.0f, usual[usual.size() / 10]);
            for (auto& v : c) v = -std::max (0.0f, v - least);
            return c;
        }

        // the level every layer that is on reaches: what they share
        Curve shared (const std::vector<LayerSetting>& set) const
        {
            Curve c; c.fill (100.0f);
            for (size_t i = 0; i < size(); ++i) if (set[i].on) { const auto v = curve (i, set[i]); for (size_t p = 0; p < c.size(); ++p) c[p] = std::min (c[p], v[p]); }
            return c;
        }

        // who is clearly the strongest at each frequency (by 1.5 dB), or -1 where they are level
        std::array<int, kPoints> leaders (const std::vector<LayerSetting>& set) const
        {
            std::array<int, kPoints> who; who.fill (-1);
            std::vector<std::pair<int, Curve>> c;
            for (size_t i = 0; i < size(); ++i) if (set[i].on) c.emplace_back ((int) i, curve (i, set[i]));
            if (c.size() < 2) return who;
            for (size_t p = 0; p < who.size(); ++p)
            {
                float best = -1000, next = -1000; int b = -1;
                for (auto& [i, v] : c) { if (v[p] > best) { next = best; best = v[p]; b = i; } else next = std::max (next, v[p]); }
                if (best - next >= 1.5f) who[p] = b;
            }
            return who;
        }

        // the widest range a layer leads in, in Hz; empty (0, 0) if it leads by less than a third of an octave anywhere
        std::pair<double, double> adds (size_t i, const std::vector<LayerSetting>& set) const
        {
            const auto who = leaders (set);
            int best = 0, from = 0;
            for (int p = 0, run = 0; p < kPoints; ++p)
            {
                run = who[(size_t) p] == (int) i ? run + 1 : 0;
                if (run > best) { best = run; from = p - run + 1; }
            }
            if (std::log2 (hz (from + best) / hz (from)) < 1.0 / 3.0) return {};
            return { hz (from), hz (from + best - 1) };
        }

        // 1: one is a copy of the other; 0: nothing in common. Time, polarity and tone all count, loudness doesn't.
        double alike (size_t i, size_t j, const std::vector<LayerSetting>& set, bool linedUp = true) const
        {
            double sum = 0, weight = 0;
            for (int k = bin (80); k <= bin (8000); ++k)
            {
                const auto u = (size_t) k;
                const double a = power (i, u) * gains[i] * gains[i], b = power (j, u) * gains[j] * gains[j];
                sum += 2.0 * gains[i] * gains[j] * pair (i, j, u, set, linedUp) / std::max (1e-30, a + b) / k;
                weight += 1.0 / k;
            }
            return juce::jlimit (0.0, 1.0, sum / weight);
        }

        // the two layers that are on and most alike
        struct Twins { size_t a = 0, b = 0; double alike = 0; };
        Twins twins (const std::vector<LayerSetting>& set) const
        {
            Twins t;
            for (size_t i = 0; i < size(); ++i) for (size_t j = i + 1; j < size(); ++j)
                if (set[i].on && set[j].on) if (const double v = alike (i, j, set); v > t.alike) t = { i, j, v };
            return t;
        }

        // what a layer made of the blip, in place, kBlipLead samples before the blip was sent; peak 1
        Mono blip (size_t i, const LayerSetting& s, bool linedUp) const
        {
            auto v = shifted (blips[i], delayOf (i, s, linedUp));
            if (signOf (i, s, linedUp) < 0) for (auto& x : v) x = -x;
            return v;
        }
        static constexpr int kBlipLead = 200, kBlipLength = 1000;

    private:
        static constexpr int kOrder = 13, kSize = 1 << kOrder, kBins = kSize / 2 + 1;
        static constexpr double kFrom = 10.2, kTo = 21.0;
        Layers layers;
        std::vector<double> sent;                                // the test signal's own power, by bin
        std::vector<std::vector<std::complex<double>>> cross;    // conj (i) * j, by bin
        std::vector<Fit> fits;
        std::vector<float> gains;
        std::vector<Mono> blips;

        static int bin (double f) { return juce::jlimit (1, kBins - 1, juce::roundToInt (f * kSize / kRate)); }
        static double omega (size_t k) { return juce::MathConstants<double>::twoPi * (double) k / kSize; }
        double power (size_t i, size_t k) const { return cross[i * size() + i][k].real(); }
        double coherence (size_t i, size_t j, size_t k) const { return std::norm (cross[i * size() + j][k]) / std::max (1e-30, power (i, k) * power (j, k)); }

        // the in-phase part of two layers at a bin, once each has been moved and turned over
        double pair (size_t i, size_t j, size_t k, const std::vector<LayerSetting>& set, bool linedUp) const
        {
            if (i == j) return power (i, k);
            const double d = delayOf (j, set[j], linedUp) - delayOf (i, set[i], linedUp);
            return signOf (i, set[i], linedUp) * signOf (j, set[j], linedUp) * (cross[i * size() + j][k] * std::polar (1.0, -omega (k) * d)).real();
        }

        // a power against the test signal's, over a sixth of an octave around each point
        template <typename F> Curve smooth (F&& at) const
        {
            Curve c;
            for (int p = 0; p < kPoints; ++p)
            {
                const double f = hz (p);
                const int a = bin (f * 0.944), b = std::max (a + 1, bin (f * 1.059));
                double e = 0, s = 0;
                for (int k = a; k <= std::min (b, kBins - 1); ++k) { e += at ((size_t) k); s += sent[(size_t) k]; }
                c[(size_t) p] = (float) (10.0 * std::log10 (std::max (1e-12, e / s)));
            }
            return c;
        }
        Curve own (size_t i) const { return smooth ([&] (size_t k) { return power (i, k); }); }

        Fit fit (size_t i) const
        {
            Fit f;
            const auto& c = cross[i];   // against layer 0
            double sure = 0, weight = 0;
            for (int k = bin (150); k <= bin (6000); ++k) { sure += coherence (0, i, (size_t) k) / k; weight += 1.0 / k; }
            f.sure = (float) (sure / weight);
            if (f.sure < 0.1f) { f.found = false; return f; }

            // every frequency's phase gets the same say, as far as the two agree there at all: one sharp peak, with its sign
            juce::dsp::FFT fft (kOrder);
            std::vector<float> buf ((size_t) kSize * 2, 0.0f);
            for (int k = bin (150); k <= bin (8000); ++k)
            {
                const auto u = (size_t) k;
                const auto w = c[u] / std::max (1e-30, std::abs (c[u])) * coherence (0, i, u);
                buf[2 * u] = (float) w.real(); buf[2 * u + 1] = (float) w.imag();
                buf[2 * ((size_t) kSize - u)] = (float) w.real(); buf[2 * ((size_t) kSize - u) + 1] = (float) -w.imag();
            }
            fft.performRealOnlyInverseTransform (buf.data());
            const int reach = (int) at (0.03);   // ten meters
            float best = 0; int lag = 0;
            for (int t = -reach; t <= reach; ++t)
                if (const float v = buf[(size_t) ((t + kSize) % kSize)]; std::abs (v) > std::abs (best)) { best = v; lag = t; }
            f.inverted = best < 0;

            // then, close by, the place where the two add up best to the ear: every octave the same say
            double top = -1e30;
            for (double t = lag - 6.0; t <= lag + 6.0; t += 0.02)
            {
                double v = 0;
                for (int k = bin (100); k <= bin (6000); ++k)
                {
                    const auto u = (size_t) k;
                    v += (c[u] * std::polar (1.0, omega (u) * t)).real() / std::sqrt (std::max (1e-30, power (0, u) * power (i, u))) / k;
                }
                if (f.inverted) v = -v;
                if (v > top) { top = v; f.lag = t; }
            }
            return f;
        }
    };

    // a tone curve as a filter with no delay and nothing ahead of the sound, so that a NAM can learn it (minimum phase)
    inline Mono toneFilter (const XRay::Curve& dB)
    {
        constexpr int order = 14, n = 1 << order, taps = 4096;
        juce::dsp::FFT fft (order);
        std::vector<std::complex<float>> a ((size_t) n), b ((size_t) n);
        for (int k = 0; k <= n / 2; ++k)
        {
            const double f = juce::jlimit (XRay::kLow, XRay::kHigh, k * kRate / n), at = std::log (f / XRay::kLow) / std::log (XRay::kHigh / XRay::kLow) * (XRay::kPoints - 1);
            const int i = std::min (XRay::kPoints - 2, (int) at);
            const double v = dB[(size_t) i] + (at - i) * (dB[(size_t) i + 1] - dB[(size_t) i]);
            a[(size_t) k] = a[(size_t) ((n - k) % n)] = (float) (v * std::log (10.0) / 20.0);
        }
        fft.perform (a.data(), b.data(), true);
        for (int i = 1; i < n / 2; ++i) { b[(size_t) i] *= 2.0f; b[(size_t) (n - i)] = 0.0f; }
        fft.perform (b.data(), a.data(), false);
        for (auto& v : a) v = std::exp (v);
        fft.perform (a.data(), b.data(), true);
        Mono h ((size_t) taps);
        for (int i = 0; i < taps; ++i) h[(size_t) i] = b[(size_t) i].real() * (i < taps / 2 ? 1.0f : 0.5f + 0.5f * std::cos (juce::MathConstants<float>::pi * (float) (i - taps / 2) / (float) (taps / 2)));
        return h;
    }
    // v through h, a block at a time; as long as v
    inline void filter (Mono& v, const Mono& h)
    {
        constexpr int order = 15; constexpr size_t n = (size_t) 1 << order;
        const size_t step = n - h.size();
        juce::dsp::FFT fft (order);
        std::vector<float> H (2 * n, 0.0f), b (2 * n);
        std::copy (h.begin(), h.end(), H.begin());
        fft.performRealOnlyForwardTransform (H.data());
        Mono out (v.size() + n, 0.0f);
        for (size_t p = 0; p < v.size(); p += step)
        {
            std::fill (b.begin(), b.end(), 0.0f);
            std::copy_n (v.begin() + (long) p, std::min (step, v.size() - p), b.begin());
            fft.performRealOnlyForwardTransform (b.data());
            for (size_t k = 0; k < n; ++k)
            {
                const auto y = std::complex<float> (b[2 * k], b[2 * k + 1]) * std::complex<float> (H[2 * k], H[2 * k + 1]);
                b[2 * k] = y.real(); b[2 * k + 1] = y.imag();
            }
            fft.performRealOnlyInverseTransform (b.data());
            for (size_t i = 0; i < n; ++i) out[p + i] += b[i];
        }
        out.resize (v.size());
        v = std::move (out);
    }

    // the layers that are on, summed; peak at -6 dB. All of them whole recordings. `trim`: without what piles up.
    struct Pair { Mono left, right; };
    inline Pair sum (const XRay& x, const std::vector<LayerSetting>& set, bool linedUp, double from, double to, bool twoSides, bool trim = false)
    {
        Pair out;
        for (size_t i = 0; i < x.size(); ++i)
        {
            if (! set[i].on) continue;
            const auto& a = x.all()[i]->audio;
            const size_t p = std::min (a.size(), at (from)), q = to > 1e6 ? a.size() : std::min (a.size(), at (to));
            const auto v = shifted (Mono (a.begin() + (long) p, a.begin() + (long) q), x.delayOf (i, set[i], linedUp));
            const float g = (float) (x.gainOf (i, set[i]) * x.signOf (i, set[i], linedUp));
            const auto side = ring::sidesOf (x.all()[i]->spot);
            auto add = [&v] (Mono& into, float gain) { if (into.size() < v.size()) into.resize (v.size(), 0.0f); if (gain != 0.0f) for (size_t s = 0; s < v.size(); ++s) into[s] += gain * v[s]; };
            add (out.left, twoSides ? g * side.left : g);
            if (twoSides) add (out.right, g * side.right);
        }
        if (trim)
        {
            const auto cut = x.pileUp (set, twoSides);
            if (*std::min_element (cut.begin(), cut.end()) < -0.05f) { const auto h = toneFilter (cut); filter (out.left, h); if (twoSides) filter (out.right, h); }
        }
        if (const float top = std::max (peakOf (out.left), peakOf (out.right)); top > 0) for (auto* m : { &out.left, &out.right }) for (auto& v : *m) v *= 0.5f / top;
        return out;
    }
    inline Mono mix (const XRay& x, const std::vector<LayerSetting>& set, bool linedUp, double from = 0, double to = 1e9, bool trim = false) { return sum (x, set, linedUp, from, to, false, trim).left; }
    // the ring as a left and a right recording, in step with each other and at one common gain
    inline Pair mixPair (const XRay& x, const std::vector<LayerSetting>& set, bool linedUp, double from = 0, double to = 1e9, bool trim = false) { return sum (x, set, linedUp, from, to, true, trim); }
}
