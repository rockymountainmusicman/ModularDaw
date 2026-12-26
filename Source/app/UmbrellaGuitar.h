#pragma once

// TheUmbrella's test guitar: a few bars played on strings that are worked out, not recorded, so any pickup can be put
// anywhere along them. No window and no audio device here (tests/UmbrellaTest.cpp).
//   A string is the sum of its overtones. Where the pick strikes and where the pickup sits decide how much of each
//   there is: an overtone with a still point over the pickup isn't heard. A fretted string is shorter, so the same
//   pickup sits further along it. A humbucker listens in two places at once. The coil and the cable then add their
//   peak and take the top off.
#include "UmbrellaSignal.h"

namespace umbrella::guitar
{
    struct Pickup
    {
        const char* group; const char* name;
        double scale;                     // mm, nut to bridge
        std::array<double, 2> at;         // mm from the bridge; the second is 0 if only one pickup is on
        double coils, window;             // mm between a humbucker's coils (0: single coil); mm of string each coil hears
        double peakHz, peak;              // where coil and cable ring, and how much (Q)
        float level;                      // dB against a single coil
        bool twelve = false;
    };

    inline const std::vector<Pickup>& pickups()
    {
        static const std::vector<Pickup> v {
            { "Single coil, two pickups", "Bridge", 648, { 38, 0 }, 0, 9, 3900, 2.6, 0 },
            { "Single coil, two pickups", "Both", 648, { 38, 158 }, 0, 9, 4300, 1.9, -1 },
            { "Single coil, two pickups", "Neck", 648, { 158, 0 }, 0, 12, 4600, 1.6, -1 },
            { "Single coil, three pickups", "Bridge and middle", 648, { 42, 99 }, 0, 9, 4900, 2.0, -1 },
            { "Single coil, three pickups", "Middle", 648, { 99, 0 }, 0, 9, 4400, 2.4, 0 },
            { "Humbucker", "Bridge", 628, { 46, 0 }, 19, 10, 2700, 1.7, 5 },
            { "Humbucker", "Both", 628, { 46, 152 }, 19, 10, 3000, 1.4, 4 },
            { "Humbucker", "Neck", 628, { 152, 0 }, 19, 10, 2900, 1.5, 4 },
            { "Soapbar", "Bridge", 628, { 46, 0 }, 0, 20, 3000, 2.0, 3 },
            { "Soapbar", "Neck", 628, { 152, 0 }, 0, 20, 3200, 1.8, 3 },
            { "Twelve-string", "Bridge", 629, { 50, 0 }, 0, 12, 4800, 2.0, 0, true },
            { "Twelve-string", "Neck", 629, { 160, 0 }, 0, 12, 5000, 1.7, 0, true } };
        return v;
    }

    struct Note { double time, length; int string, fret; double hard; bool muted = false; };   // string 0 is the low E

    // chords, a palm-muted run, an open arpeggio and a line up the neck: 8 seconds
    inline const std::vector<Note>& playing()
    {
        static const std::vector<Note> v = []
        {
            std::vector<Note> n;
            auto strum = [&] (double t, double l, std::array<int, 6> f, double hard, bool up = false)
            { for (int i = 0; i < 6; ++i) { const int s = up ? 5 - i : i; if (f[(size_t) s] >= 0) n.push_back ({ t + 0.011 * i, l, s, f[(size_t) s], hard * (0.85 + 0.05 * ((i * 7) % 4)) }); } };
            strum (0.0, 0.85, { 0, 2, 2, 1, 0, 0 }, 1.0);
            strum (0.9, 0.28, { 0, 2, 2, 1, 0, 0 }, 0.6, true);
            strum (1.2, 0.55, { -1, 0, 2, 2, 2, 0 }, 0.95);
            strum (1.8, 0.35, { 3, 2, 0, 0, 0, 3 }, 0.9);
            const int run[] { 0, 0, 3, 0, 5, 0, 3, 2 };
            for (int i = 0; i < 8; ++i) n.push_back ({ 2.2 + 0.15 * i, 0.14, i % 2 == 0 && i > 1 ? 1 : 0, run[i], i % 2 == 0 ? 0.9 : 0.7, true });
            const int as[] { 1, 2, 3, 4, 5, 4, 3, 2 }, af[] { 3, 2, 0, 1, 0, 1, 0, 2 };
            for (int i = 0; i < 8; ++i) n.push_back ({ 3.5 + 0.2 * i, 1.7 - 0.2 * i, as[i], af[i], 0.45 + 0.04 * (i % 3) });
            const int ls[] { 2, 3, 3, 4, 4, 5, 4, 4 }, lf[] { 14, 12, 14, 12, 15, 12, 15, 12 };
            for (int i = 0; i < 8; ++i) n.push_back ({ 5.3 + 0.18 * i, i == 7 ? 0.5 : 0.17, ls[i], lf[i], 0.8 });
            strum (7.0, 0.95, { 0, 2, 2, 0, 0, 0 }, 1.0);
            return n;
        }();
        return v;
    }
    inline constexpr double kSeconds = 8.0;

    // one string, added to `out`
    inline void pluck (Mono& out, const Pickup& p, const Note& n, double hz, double cents, double level)
    {
        const double pi = juce::MathConstants<double>::pi, f0 = hz * std::pow (2.0, n.fret / 12.0 + cents / 1200.0);
        const double length = p.scale * std::pow (2.0, -n.fret / 12.0), pick = std::min (0.45, 95.0 / length);
        const double stiff = 5.0e-5 * std::pow (f0 / 110.0, 0.4);
        const size_t from = at (n.time), sound = at (n.length), ring = at (0.09);
        for (int k = 1; k < 90; ++k)
        {
            const double f = k * f0 * std::sqrt (1.0 + stiff * k * k);
            if (f > 15000.0) break;
            // what the pickups hear of this overtone
            double heard = 0; int on = 0;
            for (double d : p.at) if (d > 0)
            {
                ++on;
                const double half = pi * k * p.window / length / 2;
                heard += std::sin (pi * k * d / length) * std::cos (pi * k * p.coils / 2 / length) * (half > 1e-9 ? std::sin (half) / half : 1.0);
            }
            // a softer pick stroke has fewer of the high ones
            const double a = level * n.hard * heard / on * std::sin (pi * k * pick) / k / (1.0 + std::pow (f / (900.0 + 1500.0 * n.hard), 2.0));
            const double loss = n.muted ? 9.0 + 0.012 * f : 0.7 + 0.0024 * f;
            // `a` can be negative, which std::polar doesn't take: on a Mac it gives nan
            std::complex<double> z = a * std::polar (1.0, 0.7 * k * k), step = std::polar (std::exp (-loss / kRate), 2 * pi * f / kRate);
            const double stop = std::exp (-60.0 / kRate);
            for (size_t i = 0; i < sound + ring && from + i < out.size(); ++i)
            {
                const double in = std::min (1.0, (double) i / 24.0);
                out[from + i] += (float) (z.imag() * in);
                z *= step;
                if (i >= sound) z *= stop;
            }
        }
    }

    // the playing through a pickup, single coils at -24 dB on average
    inline Mono play (const Pickup& p)
    {
        constexpr std::array<double, 6> open { 82.407, 110.0, 146.832, 195.998, 246.942, 329.628 };
        auto render = [&open] (const Pickup& q)
        {
            Mono v (at (kSeconds), 0.0f);
            for (auto& n : playing())
            {
                const double hz = open[(size_t) n.string];
                pluck (v, q, n, hz, 0, 1.0);
                if (q.twelve) { auto m = n; m.time += 0.004; pluck (v, q, m, n.string < 4 ? 2 * hz : hz, 3.0, 0.7); }
            }
            const double w = juce::MathConstants<double>::twoPi * q.peakHz / kRate, alpha = std::sin (w) / (2 * q.peak), c = std::cos (w), a0 = 1 + alpha;
            double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
            for (auto& s : v)
            {
                const double x = s, y = ((1 - c) / 2 * x + (1 - c) * x1 + (1 - c) / 2 * x2 + 2 * c * y1 - (1 - alpha) * y2) / a0;
                x2 = x1; x1 = x; y2 = y1; y1 = y; s = (float) y;
            }
            return v;
        };
        auto v = render (p);
        const float g = (float) (std::pow (10.0, (-24.0 + p.level) / 20.0) / std::max (1e-9, rmsOf (v)));
        for (auto& s : v) s *= g;
        const size_t fade = at (0.05);
        for (size_t i = 0; i < fade; ++i) v[v.size() - 1 - i] *= (float) i / (float) fade;
        return v;
    }

    // up to ten seconds of a recording, from where the playing starts
    inline Mono own (const juce::File& f, juce::String& problem)
    {
        double rate = 0;
        auto v = readWav (f, rate);
        if (v.empty()) { problem = "That file can't be read. Choose a WAV of up to ten minutes."; return {}; }
        const float top = peakOf (v);
        if (top < 0.001f) { problem = "That recording is silent."; return {}; }
        size_t from = 0; while (std::abs (v[from]) < 0.05f * top) ++from;
        from -= std::min (from, (size_t) (0.02 * rate));
        v = Mono (v.begin() + (long) from, v.begin() + (long) std::min (v.size(), from + (size_t) (10.0 * rate)));
        return resample (v, rate, kRate);
    }
}
