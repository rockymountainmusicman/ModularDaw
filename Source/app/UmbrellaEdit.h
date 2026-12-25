#pragma once
#include "UmbrellaXray.h"

// TheUmbrella's Edit step: EQ, a compressor and a normalizer on a finished capture, before it is trained. The capture
// itself is never changed; this works out a second recording from it. A pair's two sides go through together, so that
// they keep their balance.
namespace umbrella
{
    struct EditSettings
    {
        // 1 and 4 are shelves, 2 and 3 are bells
        struct Band { double hz = 1000, dB = 0, q = 0.9; };
        static constexpr int kBands = 4;
        static constexpr double kMost = 15.0;               // dB either way
        static constexpr double kCutLow = 20.0, kCutHigh = 20000.0;   // the cuts are off there
        std::array<Band, kBands> bands { Band { 120, 0, 0.7 }, Band { 450, 0, 0.9 }, Band { 2200, 0, 0.9 }, Band { 6000, 0, 0.7 } };
        double lowCut = kCutLow, highCut = kCutHigh;

        // A NAM A2 hears only the last 6347 samples, 0.13 s. A compressor that lets go slower than about 50 ms depends on
        // more than that, and no training could get it right, so the release ends there.
        static constexpr double kSlowest = 50.0;
        bool squeeze = false;
        double depth = 14, ratio = 3, attack = 10, release = 40;   // depth: dB below the loud notes where it starts; both times in ms

        bool normalize = false;
        double peak = -1.0;

        bool shaped() const { return lowCut > kCutLow || highCut < kCutHigh || std::any_of (bands.begin(), bands.end(), [] (const Band& b) { return b.dB != 0.0; }); }
        bool any() const { return shaped() || squeeze || normalize; }

        juce::var toVar() const
        {
            auto* o = new juce::DynamicObject();
            juce::Array<juce::var> list;
            for (auto& b : bands) { auto* k = new juce::DynamicObject(); k->setProperty ("hz", b.hz); k->setProperty ("db", b.dB); k->setProperty ("q", b.q); list.add (juce::var (k)); }
            o->setProperty ("eq", list); o->setProperty ("lowCut", lowCut); o->setProperty ("highCut", highCut);
            o->setProperty ("compressor", squeeze); o->setProperty ("depthDb", depth); o->setProperty ("ratio", ratio); o->setProperty ("attackMs", attack); o->setProperty ("releaseMs", release);
            o->setProperty ("normalize", normalize); o->setProperty ("peakDb", peak);
            return juce::var (o);
        }
        static EditSettings from (const juce::var& v)
        {
            EditSettings s;
            auto get = [] (const juce::var& o, const char* n, double otherwise, double lo, double hi) { const double x = o.hasProperty (n) ? (double) o[n] : otherwise; return std::isfinite (x) ? juce::jlimit (lo, hi, x) : otherwise; };
            for (int i = 0; i < std::min (kBands, v["eq"].size()); ++i)
            { auto& b = s.bands[(size_t) i]; const auto k = v["eq"][i]; b = { get (k, "hz", b.hz, XRay::kLow, XRay::kHigh), get (k, "db", 0, -kMost, kMost), get (k, "q", b.q, 0.3, 6.0) }; }
            s.lowCut = get (v, "lowCut", kCutLow, kCutLow, 400); s.highCut = get (v, "highCut", kCutHigh, 1500, kCutHigh);
            s.squeeze = (bool) v["compressor"]; s.depth = get (v, "depthDb", s.depth, 0, 40); s.ratio = get (v, "ratio", s.ratio, 1, 20);
            s.attack = get (v, "attackMs", s.attack, 0.1, 30); s.release = get (v, "releaseMs", s.release, 5, kSlowest);
            s.normalize = (bool) v["normalize"]; s.peak = get (v, "peakDb", s.peak, -12, 0);
            return s;
        }
    };

    namespace edit
    {
        // RBJ's cookbook, in double precision
        struct Filter
        {
            double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
            enum Kind { lowShelf, bell, highShelf, lowCut, highCut };
            static Filter make (Kind kind, double hz, double q, double dB = 0)
            {
                const double w = juce::MathConstants<double>::twoPi * std::min (hz, 0.49 * kRate) / kRate, c = std::cos (w), s = std::sin (w) / (2 * q), A = std::pow (10.0, dB / 40.0), r = 2 * std::sqrt (A) * s;
                double b[3], a[3];
                switch (kind)
                {
                    case bell:      b[0] = 1 + s * A; b[1] = -2 * c; b[2] = 1 - s * A; a[0] = 1 + s / A; a[1] = -2 * c; a[2] = 1 - s / A; break;
                    case lowShelf:  b[0] = A * (A + 1 - (A - 1) * c + r); b[1] = 2 * A * (A - 1 - (A + 1) * c); b[2] = A * (A + 1 - (A - 1) * c - r);
                                    a[0] = A + 1 + (A - 1) * c + r; a[1] = -2 * (A - 1 + (A + 1) * c); a[2] = A + 1 + (A - 1) * c - r; break;
                    case highShelf: b[0] = A * (A + 1 + (A - 1) * c + r); b[1] = -2 * A * (A - 1 + (A + 1) * c); b[2] = A * (A + 1 + (A - 1) * c - r);
                                    a[0] = A + 1 - (A - 1) * c + r; a[1] = 2 * (A - 1 - (A + 1) * c); a[2] = A + 1 - (A - 1) * c - r; break;
                    case lowCut:    b[0] = b[2] = (1 + c) / 2; b[1] = -(1 + c); a[0] = 1 + s; a[1] = -2 * c; a[2] = 1 - s; break;
                    case highCut: default: b[0] = b[2] = (1 - c) / 2; b[1] = 1 - c; a[0] = 1 + s; a[1] = -2 * c; a[2] = 1 - s; break;
                }
                return { b[0] / a[0], b[1] / a[0], b[2] / a[0], a[1] / a[0], a[2] / a[0] };
            }
            void run (Mono& v) const
            {
                double z1 = 0, z2 = 0;
                for (auto& x : v) { const double in = x, out = b0 * in + z1; z1 = b1 * in - a1 * out + z2; z2 = b2 * in - a2 * out; x = (float) out; }
            }
            double dbAt (double hz) const
            {
                const auto z = std::polar (1.0, -juce::MathConstants<double>::twoPi * hz / kRate);
                return 20.0 * std::log10 (std::max (1e-9, std::abs ((b0 + z * (b1 + z * b2)) / (1.0 + z * (a1 + z * a2)))));
            }
        };

        inline std::vector<Filter> filters (const EditSettings& s)
        {
            std::vector<Filter> v;
            if (s.lowCut > EditSettings::kCutLow) v.push_back (Filter::make (Filter::lowCut, s.lowCut, 0.7071));
            for (size_t i = 0; i < s.bands.size(); ++i)
                if (auto& b = s.bands[i]; b.dB != 0.0) v.push_back (Filter::make (i == 0 ? Filter::lowShelf : i + 1 == s.bands.size() ? Filter::highShelf : Filter::bell, b.hz, b.q, b.dB));
            if (s.highCut < EditSettings::kCutHigh) v.push_back (Filter::make (Filter::highCut, s.highCut, 0.7071));
            return v;
        }

        // what the EQ does, over the X-ray's frequencies
        inline XRay::Curve response (const EditSettings& s)
        {
            XRay::Curve c; c.fill (0.0f);
            for (auto& f : filters (s)) for (int p = 0; p < XRay::kPoints; ++p) c[(size_t) p] += (float) f.dbAt (XRay::hz (p));
            return c;
        }

        // a capture's tone over the same frequencies, a third of an octave at a time; 0 dB is its strongest
        inline XRay::Curve toneOf (const std::vector<Mono>& sides)
        {
            constexpr int order = 14, n = 1 << order;
            juce::dsp::FFT fft (order);
            std::vector<double> sum ((size_t) n / 2 + 2, 0.0);   // running, so that a band is one subtraction
            std::vector<float> b ((size_t) n * 2);
            for (auto& v : sides) for (size_t p = at (18); p + (size_t) n <= std::min (v.size(), at (60)); p += (size_t) n)
            {
                std::fill (b.begin(), b.end(), 0.0f);
                for (int i = 0; i < n; ++i) b[(size_t) i] = v[p + (size_t) i] * (0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) n));
                fft.performRealOnlyForwardTransform (b.data(), true);
                for (size_t k = 0; k <= (size_t) n / 2; ++k) sum[k + 1] += (double) b[2 * k] * b[2 * k] + (double) b[2 * k + 1] * b[2 * k + 1];
            }
            for (size_t k = 1; k < sum.size(); ++k) sum[k] += sum[k - 1];
            XRay::Curve c;
            for (int p = 0; p < XRay::kPoints; ++p)
            {
                const double hz = XRay::hz (p), half = std::pow (2.0, 1.0 / 6.0);
                const auto lo = (size_t) std::floor (hz / half * n / kRate), hi = std::min (sum.size() - 1, std::max (lo + 1, (size_t) std::ceil (hz * half * n / kRate)));
                c[(size_t) p] = (float) (10.0 * std::log10 (std::max (1e-12, sum[hi] - sum[lo])));
            }
            const float top = *std::max_element (c.begin(), c.end());
            for (auto& v : c) v -= top;
            return c;
        }
    }

    struct Edited
    {
        std::vector<Mono> sides;
        float before = -100, after = -100, most = 0;   // the peaks in dB, and the most the compressor took off the playing
        bool heldBack = false;                         // turned down only so that it wouldn't clip
        static constexpr double kFrom = 181, kTo = 189;   // the passage that is listened to, and drawn:
        static constexpr size_t kDrawn = 440;
        std::array<float, kDrawn> level {}, cut {};    // how loud it is going in, 0 to 1, and dB taken off
    };

    // `go`: asked now and then; false stops it, and what comes back has no sides
    inline Edited applyEdits (const std::vector<Mono>& capture, const EditSettings& s, const std::function<bool()>& go = {})
    {
        Edited r;
        r.sides = capture;
        auto loudest = [&r] (size_t from) { float p = 0; for (auto& v : r.sides) p = std::max (p, peakOf (v, from)); return p; };
        r.before = toDb (loudest (0));
        for (auto& f : edit::filters (s)) for (auto& v : r.sides) { if (go && ! go()) return {}; f.run (v); }

        const size_t n = r.sides.empty() ? 0 : r.sides.front().size();
        // how loud the loud notes are: of the playing, not the clicks and the noise before it, and not its one hardest hit either
        double top = -100;
        const size_t playing = std::min (n, at (18));
        {
            std::vector<float> loud;
            const size_t w = at (0.05);
            for (size_t i = playing; i + w <= n; i += w) { float p = 0; for (auto& v : r.sides) p = std::max (p, peakOf (v, i, i + w)); loud.push_back (p); }
            if (! loud.empty()) { const auto k = loud.begin() + (long) ((loud.size() - 1) * 98 / 100); std::nth_element (loud.begin(), k, loud.end()); top = toDb (*k); }
        }
        const double drawnFrom = (double) at (Edited::kFrom), perPoint = (double) (at (Edited::kTo) - at (Edited::kFrom)) / (double) Edited::kDrawn;
        const double threshold = top - s.depth, knee = 6.0, slope = 1.0 - 1.0 / s.ratio;
        const double in = std::exp (-1.0 / (s.attack * 1e-3 * kRate)), out = std::exp (-1.0 / (s.release * 1e-3 * kRate));
        const float quiet = (float) std::pow (10.0, (threshold - knee / 2) / 20.0);   // nothing happens below this
        double over = 0;   // dB being taken off now
        for (size_t i = 0; i < n; ++i)
        {
            if (go && i % (1 << 18) == 0 && ! go()) return {};
            float x = 0;
            for (auto& v : r.sides) x = std::max (x, std::abs (v[i]));
            if (s.squeeze)
            {
                double want = 0;
                if (x > quiet) { const double d = 20.0 * std::log10 ((double) x) - threshold; want = slope * (d >= knee / 2 ? d : (d + knee / 2) * (d + knee / 2) / (2 * knee)); }
                over = want + (want > over ? in : out) * (over - want);
                if (over < 1e-6) over = 0;
                if (over > 0) { const auto g = (float) std::exp (-over * 0.11512925464970229); for (auto& v : r.sides) v[i] *= g; }
                if (i >= playing) r.most = std::max (r.most, (float) over);
            }
            if (const double p = ((double) i - drawnFrom) / perPoint; p >= 0 && p < (double) Edited::kDrawn)
            { auto& l = r.level[(size_t) p]; l = std::max (l, x); auto& c = r.cut[(size_t) p]; c = std::max (c, (float) over); }
        }
        if (const float big = *std::max_element (r.level.begin(), r.level.end()); big > 0) for (auto& l : r.level) l /= big;

        const float peak = loudest (0);
        double gain = 1;
        if (s.normalize) gain = peak > 0 ? std::pow (10.0, s.peak / 20.0) / peak : 1.0;
        else if (toDb (peak) > std::max (r.before, -0.18f)) { gain = 0.98 / peak; r.heldBack = true; }
        if (gain != 1.0) for (auto& v : r.sides) for (auto& x : v) x = (float) (x * gain);
        r.after = toDb (loudest (0));
        return r;
    }
}
