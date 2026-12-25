#pragma once

// TheUmbrella's impulse responses: a cabinet, or a room, plate, spring or reverb unit, captured with a sweep. The sweep
// is laid out like the test signal from 9 seconds in (quiet, a blip at 10.5, sound to 21), so the same X-ray lines up
// several mics on it. No window and no audio device here (tests/UmbrellaTest.cpp).
//   sweep         what is played: ten seconds from 20 Hz to 20 kHz, and quiet after it for the tail
//   analyseSweep  level, delay, noise and distortion of what came back, and the recording lined up
//   impulse       the impulse response itself, trimmed and levelled
#include "UmbrellaXray.h"

namespace umbrella::ir
{
    inline constexpr double kStart = 9.0, kFrom = 11.0, kSeconds = 10.0, kLowest = 20.0, kHighest = 20000.0;
    inline constexpr int kCabinet = 8192;          // samples: 171 ms, more than any cabinet, and what hardware loaders take
    inline constexpr double kLongest = 7.0;        // seconds of reverb

    inline Mono sweep (bool space)
    {
        Mono v (at (kFrom - kStart + kSeconds + (space ? kLongest : 0.5)), 0.0f);
        v[at (10.5 - kStart)] = 0.5f;
        const double rate = kSeconds / std::log (kHighest / kLowest);
        const size_t from = at (kFrom - kStart), n = at (kSeconds), in = at (0.05), out = at (0.005);
        for (size_t i = 0; i < n; ++i)
        {
            const double t = (double) i / kRate, phase = juce::MathConstants<double>::twoPi * kLowest * rate * (std::exp (t / rate) - 1.0);
            const double fade = std::min ({ 1.0, (double) i / (double) in, (double) (n - i) / (double) out });
            v[from + i] = (float) (0.5 * std::sin (phase) * (0.5 - 0.5 * std::cos (juce::MathConstants<double>::pi * fade)));
        }
        return v;
    }
    // the same with the quiet nine seconds before it, as the X-ray counts time
    inline Mono whole (const Mono& s) { Mono v (at (kStart), 0.0f); v.insert (v.end(), s.begin(), s.end()); return v; }

    inline Mono convolve (const Mono& a, const Mono& b)
    {
        int order = 1;
        while ((size_t) (1 << order) < a.size() + b.size()) ++order;
        const size_t n = (size_t) 1 << order;
        juce::dsp::FFT fft (order);
        Mono x (n * 2, 0.0f), y (n * 2, 0.0f);
        std::copy (a.begin(), a.end(), x.begin()); std::copy (b.begin(), b.end(), y.begin());
        fft.performRealOnlyForwardTransform (x.data()); fft.performRealOnlyForwardTransform (y.data());
        for (size_t k = 0; k < n; ++k)
        {
            const std::complex<float> p = std::complex<float> (x[2 * k], x[2 * k + 1]) * std::complex<float> (y[2 * k], y[2 * k + 1]);
            x[2 * k] = p.real(); x[2 * k + 1] = p.imag();
        }
        fft.performRealOnlyInverseTransform (x.data());
        x.resize (a.size());
        return x;
    }

    // what turns `sent` into `rec`. Time runs in a circle: the end of it is the time before zero, where the sweep puts
    // whatever the gear distorted, each harmonic in its own place.
    inline Mono divide (const Mono& rec, const Mono& sent)
    {
        int order = 1;
        while ((size_t) (1 << order) < rec.size() + sent.size()) ++order;
        const size_t n = (size_t) 1 << order;
        juce::dsp::FFT fft (order);
        Mono y (n * 2, 0.0f), x (n * 2, 0.0f);
        std::copy (rec.begin(), rec.end(), y.begin()); std::copy (sent.begin(), sent.end(), x.begin());
        fft.performRealOnlyForwardTransform (y.data()); fft.performRealOnlyForwardTransform (x.data());
        double e = 0; size_t m = 0;
        for (size_t k = (size_t) (8000.0 * (double) n / kRate); k < (size_t) (16000.0 * (double) n / kRate); ++k, ++m) e += (double) x[2 * k] * x[2 * k] + (double) x[2 * k + 1] * x[2 * k + 1];
        const float floor = (float) (1.0e-3 * e / (double) m);   // where nothing was sent, nothing is made up
        for (size_t k = 0; k < n; ++k)
        {
            const std::complex<float> a (x[2 * k], x[2 * k + 1]), q = std::complex<float> (y[2 * k], y[2 * k + 1]) * std::conj (a) / (std::norm (a) + floor);
            y[2 * k] = q.real(); y[2 * k + 1] = q.imag();
        }
        fft.performRealOnlyInverseTransform (y.data());
        y.resize (n);
        return y;
    }

    inline float around (const Mono& h, long i) { const long n = (long) h.size(); return h[(size_t) (((i % n) + n) % n)]; }
    inline double rmsAround (const Mono& h, long from, long to) { double e = 0; for (long i = from; i < to; ++i) e += (double) around (h, i) * around (h, i); return std::sqrt (e / (double) std::max (1L, to - from)); }

    inline Report analyseSweep (const Mono& sent, const Mono& rec, From from)
    {
        Report r;
        const bool loop = from == From::outboard;
        if (! checkLevel (r, rec, from, false)) return r;
        const auto h = divide (rec, sent);
        long peak = 0;
        for (long i = 0; i < (long) at (1.5); ++i) if (std::abs (h[(size_t) i]) > std::abs (h[(size_t) peak])) peak = i;
        // a sound that isn't the sweep is smeared evenly over all of it
        if (rmsAround (h, peak - (long) at (0.01), peak + (long) at (0.1)) < 5.0 * rmsAround (h, peak - (long) at (5.0), peak - (long) at (3.5)))
        {
            r.add (Check::problem, "Delay", "Not found", from == From::daw ? "This recording doesn't match the sweep. Is it the right file, and the same kind of IR as the sweep was saved for?" : loop ? "What came back doesn't match the sweep. Is another sound on this input?" : "The chain changes the sound too much. Turn off any modulation or pitch effect.");
            return r;
        }
        r.delay = (int) peak; r.inverted = h[(size_t) peak] < 0;
        r.aligned.assign (sent.size(), 0.0f);
        for (size_t i = 0; i < sent.size() && i + (size_t) peak < rec.size(); ++i) r.aligned[i] = rec[i + (size_t) peak];
        r.add (Check::good, "Delay", juce::String (r.delay) + (r.delay == 1 ? " sample" : " samples"), juce::String ("Measured, and removed.") + (r.inverted ? " It comes back upside down, which is normal for some gear." : ""));

        r.noiseDb = toDb (rmsOf (r.aligned, at (9.6 - kStart), at (9.95 - kStart)));
        const float gap = toDb (rmsOf (r.aligned, at (kFrom - kStart), at (kFrom - kStart + kSeconds))) - r.noiseDb;
        const auto v = r.noiseDb < -120.0f ? juce::String ("None") : juce::String (juce::roundToInt (r.noiseDb)) + " dB";
        if (gap < 20.0f) r.add (Check::problem, "Noise", v, "Too much hum or noise. Check the grounding, or turn the send up.");
        else if (gap < 40.0f) r.add (Check::note, "Noise", v, "Some noise will be left in the tail. Turn the send up if the gear stays clean.");
        else r.add (Check::good, "Noise", v, "Quiet enough.");

        // the harmonics land ahead of the sound, at known places; the quiet beside them is the measure's own noise
        double bent = 0;
        const double rate = kSeconds / std::log (kHighest / kLowest);
        const long half = (long) at (0.03);
        for (int n = 2; n <= 4; ++n)
        {
            const long c = peak - (long) at (rate * std::log ((double) n));
            const double here = rmsAround (h, c - half, c + half), beside = rmsAround (h, c - 5 * half, c - 3 * half);
            bent += std::max (0.0, here * here - beside * beside);
        }
        const double straight = rmsAround (h, peak - half, peak + half), share = std::sqrt (bent) / std::max (1e-12, straight);
        const auto p = juce::String (share * 100.0, 1) + "%";
        if (share > 0.15) r.add (Check::problem, "Distortion", p, "An IR can't hold distortion. Turn the send down, or capture this as a NAM.");
        else if (share > 0.04) r.add (Check::note, "Distortion", p, "A little is lost, because an IR can't hold distortion. A lower send is cleaner.");
        else r.add (Check::good, "Distortion", p, "Clean, as an IR has to be.");
        r.bands = bandsOf (r.aligned, at (kFrom - kStart), r.aligned.size());
        r.usable = ! r.anyProblem();
        return r;
    }

    struct Impulse { Mono sound; long onset = 0; float gain = 1; };   // gain: what brought it to its level

    // `rec`: a sweep lined up by analyseSweep, or a mix of them. `onset`: where to start it, to keep several in step.
    inline Impulse impulse (const Mono& rec, const Mono& sent, bool space, const long* onset = nullptr)
    {
        const auto h = divide (rec, sent);
        const long reach = (long) at (0.03);
        long peak = 0;
        for (long i = -reach; i < reach; ++i) if (std::abs (around (h, i)) > std::abs (around (h, peak))) peak = i;
        const float top = std::abs (around (h, peak));
        Impulse r;
        r.onset = peak;
        if (onset != nullptr) r.onset = *onset;
        else for (long i = peak - (long) at (0.005); i < peak; ++i) if (std::abs (around (h, i)) > 0.02f * top) { r.onset = i; break; }
        constexpr long lead = 16;   // a breath before it, so its very start isn't cut
        long n = kCabinet;
        if (space)
        {
            // as long as it stands out from the noise
            const long step = (long) at (0.02), longest = (long) at (kLongest) - step;
            const double floor = 1.6 * rmsAround (h, longest - (long) at (0.4), longest);
            n = longest;
            while (n > kCabinet && rmsAround (h, r.onset + n - step, r.onset + n) < std::max (floor, 1.0e-5 * top)) n -= step;
        }
        r.sound.resize ((size_t) n);
        const long fade = space ? std::min (n / 4, (long) at (0.3)) : n / 8;
        for (long i = 0; i < n; ++i)
        {
            const double in = std::min (1.0, (double) (i + 1) / lead), out = std::min (1.0, (double) (n - i) / (double) fade);
            r.sound[(size_t) i] = around (h, r.onset - lead + i) * (float) (in * (0.5 - 0.5 * std::cos (juce::MathConstants<double>::pi * out)));
        }
        if (const float p = peakOf (r.sound); p > 0) { r.gain = 0.89f / p; for (auto& s : r.sound) s *= r.gain; }
        return r;
    }

    // a left and a right one, in step and at one common gain. `onset`: as in impulse().
    inline Pair impulses (const Pair& rec, const Mono& sent, bool space, const long* onset = nullptr)
    {
        auto l = impulse (rec.left, sent, space, onset);
        const long start = l.onset;
        auto r = impulse (rec.right, sent, space, &start);
        const float g = std::min (l.gain, r.gain);
        for (auto& s : l.sound) s *= g / l.gain;
        for (auto& s : r.sound) s *= g / r.gain;
        const size_t n = std::max (l.sound.size(), r.sound.size());
        l.sound.resize (n, 0.0f); r.sound.resize (n, 0.0f);
        return { std::move (l.sound), std::move (r.sound) };
    }

    inline juce::File home() { return edition::documentsFor ("TheUmbrella IRs"); }

    // "Name.wav", and "Name - SM57.wav" for each mic when there are several. Never over an earlier one.
    // With `sides` (a ring): "Name stereo.wav" for what loads stereo, and "Name L.wav" and "Name R.wav" for what doesn't.
    inline juce::File sideOf (const juce::File& f, const char* side) { return f.getSiblingFile (f.getFileNameWithoutExtension() + " " + side + ".wav"); }
    inline juce::File save (const juce::File& parent, const juce::String& wanted, const Mono& rec, const Mono& sent, bool space, const XRay* x, const std::vector<LayerSetting>& set, juce::String& err, const Pair* sides = nullptr)
    {
        auto name = juce::File::createLegalFileName (wanted).trim();
        if (name.isEmpty()) name = "IR";
        auto f = parent.getChildFile (name + ".wav");
        for (int i = 2; f.exists(); ++i) f = parent.getChildFile (name + " " + juce::String (i) + ".wav");
        const auto all = impulse (rec, sent, space);
        bool ok = writeWav (f, all.sound);
        if (sides != nullptr)
        {
            const auto two = impulses (*sides, sent, space, &all.onset);
            ok &= writeWav (sideOf (f, "L"), two.left) && writeWav (sideOf (f, "R"), two.right) && writeWav (sideOf (f, "stereo"), two.left, &two.right);
        }
        if (x != nullptr) for (size_t i = 0; i < x->size(); ++i)
        {
            std::vector<LayerSetting> one (x->size());
            for (size_t j = 0; j < one.size(); ++j) { one[j] = set[j]; one[j].on = i == j; }
            const auto part = juce::File::createLegalFileName (f.getFileNameWithoutExtension() + " - " + juce::String (i + 1) + " " + x->all()[i]->name) + ".wav";
            ok &= writeWav (parent.getChildFile (part), impulse (mix (*x, one, true), sent, space, &all.onset).sound);
        }
        if (! ok) err = "Couldn't save to " + parent.getFullPathName();
        return f;
    }
}
