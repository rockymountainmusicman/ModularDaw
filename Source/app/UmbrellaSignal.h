#pragma once

// TheUmbrella, part 1: the test signal and what the recording of it tells. No audio device, no plugins and no window
// here, so all of it is tested without them (tests/UmbrellaTest.cpp).
//   TestSignal   NAM's standard capture signal (3:10, 48 kHz mono), fetched once from NAM's own link and checked sample
//                for sample, because the trainer only accepts exactly this one
//   resample     to the interface's rate and back, when it isn't running at 48 kHz
//   analyse      delay, drift, level, clipping, noise, tails and repeatability of a recording, and the recording itself
//                lined up with the signal
#include "Edition.h"
#include "Latency.h"
#include <juce_audio_formats/juce_audio_formats.h>

namespace umbrella
{
    inline constexpr double kRate = 48000.0;
    inline constexpr int kSignalLength = 9120000;   // 3:10
    using Mono = std::vector<float>;

    inline size_t at (double seconds) { return (size_t) std::llround (seconds * kRate); }
    inline float toDb (double gain) { return (float) (20.0 * std::log10 (std::max (1.0e-9, gain))); }

    inline float peakOf (const Mono& v, size_t from = 0, size_t to = SIZE_MAX)
    {
        float p = 0;
        for (size_t i = from; i < std::min (to, v.size()); ++i) p = std::max (p, std::abs (v[i]));
        return p;
    }
    inline double rmsOf (const Mono& v, size_t from = 0, size_t to = SIZE_MAX)
    {
        double e = 0; size_t n = 0;
        for (size_t i = from; i < std::min (to, v.size()); ++i, ++n) e += (double) v[i] * v[i];
        return n > 0 ? std::sqrt (e / (double) n) : 0.0;
    }

    // how much of the target the other misses, as a share of the target's energy (NAM's ESR): 0.01 is 1%
    inline double errorRatio (const Mono& target, size_t targetFrom, const Mono& other, size_t otherFrom, size_t n)
    {
        double e = 0, t = 0;
        for (size_t i = 0; i < n; ++i)
        {
            const double a = targetFrom + i < target.size() ? target[targetFrom + i] : 0.0;
            const double b = otherFrom + i < other.size() ? other[otherFrom + i] : 0.0;
            e += (a - b) * (a - b); t += a * a;
        }
        return t > 0 ? e / t : 1.0;
    }

    // ---- files ----
    // a recording's samples (WAV, AIFF or FLAC), the louder side if it is stereo; empty if it can't be read
    inline Mono readWav (const juce::File& f, double& rate)
    {
        juce::AudioFormatManager formats; formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (f));   // null when it was moved or deleted
        if (r == nullptr || r->lengthInSamples <= 0 || r->lengthInSamples > (int64_t) (600 * 192000)) return {};
        rate = r->sampleRate;
        const int n = (int) r->lengthInSamples, ch = (int) std::max (1u, r->numChannels);
        juce::AudioBuffer<float> b (ch, n);
        r->read (&b, 0, n, 0, true, true);
        int best = 0;
        for (int c = 1; c < ch; ++c) if (b.getRMSLevel (c, 0, n) > b.getRMSLevel (best, 0, n)) best = c;
        return Mono (b.getReadPointer (best), b.getReadPointer (best) + n);
    }

    inline bool writeWav (const juce::File& f, const Mono& v, const Mono* right = nullptr)   // 24-bit, 48 kHz, mono: what the trainer takes. With `right`, stereo.
    {
        f.getParentDirectory().createDirectory();
        juce::TemporaryFile temp (f);
        {
            auto stream = temp.getFile().createOutputStream();
            if (stream == nullptr) return false;
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (stream.get(), kRate, right != nullptr ? 2u : 1u, 24, {}, 0));
            if (w == nullptr) return false;
            stream.release();
            const float* ch[] = { v.data(), right != nullptr ? right->data() : nullptr };
            if (! w->writeFromFloatArrays (ch, right != nullptr ? 2 : 1, (int) (right != nullptr ? std::min (v.size(), right->size()) : v.size()))) return false;
        }
        return temp.overwriteTargetFileWithTemporary();
    }

    // ---- the test signal ----
    struct TestSignal
    {
        static constexpr const char* kUrl = "https://drive.usercontent.google.com/download?id=1KbaS4oXXNEuh2aCPLwKrPdf5KFOjda8G&export=download&confirm=t";
        static constexpr juce::uint64 kFingerprint = 0xc10d56bf0cb28204ULL;

        static juce::File file()
        {
            const auto f = edition::dataFolder().getChildFile ("TheUmbrella").getChildFile ("test-signal.wav");
            if (edition::umbrella && ! f.existsAsFile())   // Modular DAW may have fetched it already
                if (const auto daws = edition::dataFolder().getSiblingFile ("Modular DAW").getChildFile ("TheUmbrella").getChildFile ("test-signal.wav"); daws.existsAsFile()) return daws;
            return f;
        }

        static juce::uint64 fingerprint (const Mono& v)   // of the 24-bit samples (FNV-1a)
        {
            juce::uint64 h = 0xcbf29ce484222325ULL;
            for (float x : v) h = (h ^ (juce::uint32) juce::roundToInt ((double) x * 8388608.0)) * 0x100000001b3ULL;
            return h;
        }

        // the signal from a file, or empty if it isn't exactly NAM's
        static Mono load (const juce::File& f)
        {
            double rate = 0;
            auto v = readWav (f, rate);
            if (std::abs (rate - kRate) > 0.01 || v.size() != (size_t) kSignalLength || fingerprint (v) != kFingerprint) return {};
            return v;
        }

        // keeps a file the user picked as the test signal
        static bool adopt (const juce::File& f)
        {
            if (load (f).empty()) return false;
            file().getParentDirectory().createDirectory();
            return f == file() || f.copyFileTo (file());
        }

        // from NAM's own link (27 MB). Not on the message thread.
        static bool download (const std::function<bool (double)>& progress, juce::String& err)
        {
            file().getParentDirectory().createDirectory();
            juce::TemporaryFile temp (file());
            {
                auto in = juce::URL (kUrl).createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                                                  .withConnectionTimeoutMs (15000).withNumRedirectsToFollow (5));
                auto out = temp.getFile().createOutputStream();
                if (in == nullptr) { err = "Couldn't reach NAM's download page. Check the internet connection."; return false; }
                if (out == nullptr) { err = "Couldn't write to " + file().getParentDirectory().getFullPathName(); return false; }
                const double expected = kSignalLength * 3.0;
                std::vector<char> chunk (1 << 16);
                for (;;)
                {
                    const int n = in->read (chunk.data(), (int) chunk.size());
                    if (n <= 0) break;
                    if (! out->write (chunk.data(), (size_t) n) || out->getPosition() > 200000000) { err = "Couldn't save the test signal."; return false; }
                    if (progress && ! progress (std::min (1.0, (double) out->getPosition() / expected))) return false;
                }
            }
            if (load (temp.getFile()).empty()) { err = "What came down isn't NAM's test signal (the link may be busy). Try again later, or choose the file yourself."; return false; }
            if (! temp.overwriteTargetFileWithTemporary()) { err = "Couldn't save the test signal."; return false; }
            return true;
        }
    };

    // ---- rate conversion, offline: a long windowed sinc, centred, so it adds no delay ----
    inline Mono resample (const Mono& in, double from, double to)
    {
        if (std::abs (from - to) < 0.01 || in.empty()) return in;
        constexpr int half = 48, phases = 1024;
        const double fc = std::min (1.0, to / from) * 0.96, reach = half / fc;
        const int side = (int) std::ceil (reach);
        // the kernel, sampled finely over 0..reach and read with straight lines between
        std::vector<double> k ((size_t) (side + 1) * phases + 2, 0.0);
        auto bessel = [] (double x) { double s = 1, t = 1; for (int i = 1; i < 40; ++i) { t *= (x / (2 * i)) * (x / (2 * i)); s += t; } return s; };
        const double beta = 10.0, i0 = bessel (beta), pi = juce::MathConstants<double>::pi;
        for (size_t i = 0; i < k.size(); ++i)
        {
            const double x = (double) i / phases;
            if (x > reach) break;
            const double w = bessel (beta * std::sqrt (std::max (0.0, 1.0 - (x / reach) * (x / reach)))) / i0;
            k[i] = w * (x < 1e-9 ? fc : std::sin (pi * fc * x) / (pi * x));
        }
        Mono out ((size_t) std::llround ((double) in.size() * to / from));
        for (size_t o = 0; o < out.size(); ++o)
        {
            const double p = (double) o * from / to;
            const long c = (long) std::floor (p);
            double s = 0;
            for (long i = std::max (0L, c - side + 1); i <= std::min ((long) in.size() - 1, c + side); ++i)
            {
                const double x = std::abs (p - (double) i) * phases;
                const size_t j = (size_t) x;
                if (j + 1 < k.size()) s += in[(size_t) i] * (k[j] + (x - (double) j) * (k[j + 1] - k[j]));
            }
            out[o] = (float) s;
        }
        return out;
    }

    // ---- what comes back, by octave (60 Hz to 8 kHz), 0 to 1 against the strongest: the umbrella's eight panels ----
    using Bands = std::array<float, 8>;
    inline constexpr std::array<const char*, 8> kBandNames { "60", "120", "250", "500", "1k", "2k", "4k", "8k" };

    inline Bands bandsOf (const Mono& v, size_t from, size_t to)
    {
        constexpr int order = 13, n = 1 << order;
        juce::dsp::FFT fft (order);
        std::vector<float> buf ((size_t) n * 2);
        std::array<double, 8> sum {};
        to = std::min (to, v.size());
        for (size_t p = from; p + (size_t) n <= to; p += (size_t) n)
        {
            std::fill (buf.begin(), buf.end(), 0.0f);
            for (int i = 0; i < n; ++i) buf[(size_t) i] = v[p + (size_t) i] * (0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) n));
            fft.performRealOnlyForwardTransform (buf.data(), true);
            for (int k = 1; k < n / 2; ++k)
            {
                const double hz = k * kRate / n;
                const int b = (int) std::floor (std::log2 (hz / 62.5) + 0.5);
                if (b >= 0 && b < 8) sum[(size_t) b] += (double) buf[(size_t) (2 * k)] * buf[(size_t) (2 * k)] + (double) buf[(size_t) (2 * k + 1)] * buf[(size_t) (2 * k + 1)];
            }
        }
        const double top = *std::max_element (sum.begin(), sum.end());
        Bands r {};
        if (top > 0) for (size_t b = 0; b < 8; ++b) r[b] = juce::jlimit (0.0f, 1.0f, 1.0f + (float) (10.0 * std::log10 (std::max (1e-12, sum[b] / top))) / 30.0f);   // 30 dB down is dark
        return r;
    }

    // ---- the checks ----
    struct Check
    {
        enum State { good, note, problem };
        State state = good;
        juce::String name, value, text;
    };

    struct Report
    {
        bool usable = false;            // nothing found that would spoil the training
        std::vector<Check> checks;
        int delay = 0;                  // samples at 48 kHz, taken out of `aligned`
        bool inverted = false;
        float peakDb = -180, noiseDb = -180, gainDb = 0;   // gainDb: what a plugin chain was turned down by to fit a file
        double repeat = -1;             // error between the two identical passages; -1 = not measured
        Bands bands {};
        Mono aligned;                   // the recording lined up with the signal, exactly as long

        void add (Check::State s, const char* n, juce::String v, juce::String t) { checks.push_back ({ s, n, std::move (v), std::move (t) }); }
        bool anyProblem() const { for (auto& c : checks) if (c.state == Check::problem) return true; return false; }
        const Check* find (const char* n) const { for (auto& c : checks) if (c.name == n) return &c; return nullptr; }
    };

    enum class From { outboard, plugins, daw };   // daw: the signal was played and recorded in another program

    // where `other` matches `ref` when every frequency's phase has the same say. A held note matches a cycle away nearly as
    // well as in place, but its attack and its upper harmonics don't, so this settles which it is.
    inline int sharpLag (const Mono& ref, const Mono& other, int maxLag, float* clear = nullptr)   // clear: how far it stands out
    {
        int order = 1;
        while ((size_t) (1 << order) < std::max (ref.size(), other.size()) + (size_t) maxLag) ++order;
        const int n = 1 << order;
        juce::dsp::FFT fft (order);
        std::vector<float> a ((size_t) n * 2, 0.0f), b ((size_t) n * 2, 0.0f);
        std::copy (ref.begin(), ref.end(), a.begin()); std::copy (other.begin(), other.end(), b.begin());
        fft.performRealOnlyForwardTransform (a.data()); fft.performRealOnlyForwardTransform (b.data());
        for (int k = 0; k < n; ++k)
        {
            const double hz = std::min (k, n - k) * kRate / n;
            const auto r = (size_t) (2 * k), i = r + 1;
            const float re = a[r] * b[r] + a[i] * b[i], im = a[r] * b[i] - a[i] * b[r], size = std::sqrt (re * re + im * im);
            const bool in = hz > 80 && hz < 8000 && size > 0;
            a[r] = in ? re / size : 0.0f; a[i] = in ? im / size : 0.0f;
        }
        fft.performRealOnlyInverseTransform (a.data());
        int best = 0;
        for (int t = 0; t <= maxLag; ++t) if (std::abs (a[(size_t) t]) > std::abs (a[(size_t) best])) best = t;
        if (clear != nullptr)
        {
            double e = 0; for (int t = 0; t <= maxLag; ++t) e += (double) a[(size_t) t] * a[(size_t) t];
            *clear = (float) (std::abs (a[(size_t) best]) / std::sqrt (std::max (1e-30, e / (maxLag + 1))));
        }
        return best;
    }

    // The passage a quick check plays: silence, the blips, chirps, noise and a little playing
    inline constexpr double kQuickFrom = 9.0, kQuickTo = 21.0;

    // how loud a recording came back. False: there is nothing in it.
    inline bool checkLevel (Report& r, const Mono& rec, From from, bool whole)
    {
        const bool loop = from == From::outboard, daw = from == From::daw;
        r.peakDb = toDb (peakOf (rec));
        if (r.peakDb < -70.0f)
        {
            r.add (Check::problem, "Level", "Nothing", daw ? "The recording is silent. Was the right track bounced?" : loop ? "Nothing came back. Check the cables, the output and input you chose, and that the gear is on."
                                                            : "The chain is silent. Check that nothing in it is muted or gated shut.");
            return false;
        }

        // level
        {
            size_t run = 0, longest = 0;
            const float top = peakOf (rec) * 0.999f;
            for (float x : rec) { run = std::abs (x) >= top ? run + 1 : 0; longest = std::max (longest, run); }
            const auto v = juce::String (r.peakDb, 1) + " dB";
            if (daw && r.peakDb < 0.01f && r.peakDb > -0.1f && longest >= 4) r.add (Check::problem, "Level", "Clipping", "The recording is clipped. Turn it down in the DAW and bounce it again.");
            else if (daw && r.peakDb < -36.0f) r.add (Check::note, "Level", v, "Quiet. It works, but -12 to -3 dB is best.");
            else if (daw) r.add (Check::good, "Level", v, r.peakDb > 0 ? "Louder than a file can hold, so it is turned down to fit." : "Loud enough, and no clipping.");
            else if (! loop) r.add (Check::good, "Level", v, r.peakDb > 0 ? "Louder than a file can hold, so it is turned down to fit." : "Fine for a plugin chain.");
            else if (r.peakDb > -0.1f && longest >= 4) r.add (Check::problem, "Level", "Clipping", "The return is clipping. Turn the input or the gear's output down.");
            else if (r.peakDb > -3.0f) r.add (whole ? Check::note : Check::problem, "Level", v, "Very close to clipping. Aim for -12 to -3 dB.");
            else if (r.peakDb < -30.0f) r.add (Check::problem, "Level", v, "Too quiet. Turn the input up until it reads -12 to -3 dB.");
            else if (r.peakDb < -12.0f) r.add (Check::note, "Level", v, "A little quiet. -12 to -3 dB is best.");
            else r.add (Check::good, "Level", v, "Loud enough, and no clipping.");
        }
        return true;
    }

    // `signal` is the test signal, or the piece of it that starts at `start` seconds; `rec` starts when it started
    // playing and should run on past its end by at least the delay.
    inline Report analyse (const Mono& signal, const Mono& rec, From from, double start = 0.0)
    {
        Report r;
        const bool whole = signal.size() == (size_t) kSignalLength && start <= 0.0, loop = from == From::outboard;
        if (! checkLevel (r, rec, from, whole)) return r;

        // delay: matched over the blips, chirps, noise and first playing (or all there is of it)
        auto piece = [&] (const Mono& v, double a, double b) { const size_t n = v.size(), i = std::min (n, at (a)), j = std::min (n, at (b)); return Mono (v.begin() + (long) i, v.begin() + (long) j); };
        const double lead = std::max (0.0, 10.0 - start);
        auto m = latency::correlate (piece (signal, lead, lead + 27.0), piece (rec, lead, lead + 29.0), 0, (int) at (1.5));
        {
            // a cabinet that booms can match best a cycle late: the noise passage, every frequency alike, says if it did
            float clear = 0;
            const int sharp = sharpLag (piece (signal, lead + 4.0, lead + 7.5), piece (rec, lead + 4.0, lead + 9.0), (int) at (1.5), &clear);
            if (clear > 20.0f && std::abs (sharp - m.lag) > 40)
            {
                const auto near = latency::correlate (piece (signal, lead, lead + 27.0), piece (rec, lead, lead + 29.0), std::max (0, sharp - 20), sharp + 20);
                m.lag = sharp; m.inverted = near.inverted; m.score = std::max (0.03f, near.score);
            }
        }
        if (m.score < 0.03f)
        {
            r.add (Check::problem, "Delay", "Not found", from == From::daw ? "This recording doesn't match the test signal. Is it the right file, with NAM or IR chosen as it was for the signal?"
                                                              : loop ? "What came back doesn't match the test signal. Is another sound on this input?"
                                                              : "The chain changes the sound too much to line it up. Turn off any reverb, delay or pitch effect.");
            return r;
        }
        r.delay = m.lag; r.inverted = m.inverted;

        r.aligned.assign (signal.size(), 0.0f);
        for (size_t i = 0; i < signal.size() && i + (size_t) m.lag < rec.size(); ++i) r.aligned[i] = rec[i + (size_t) m.lag];
        const long missing = (long) signal.size() + m.lag - (long) rec.size();
        if (missing > (long) at (0.5)) r.add (Check::problem, "Length", juce::String ((double) missing / kRate, 1) + " s short", "The recording stopped before the test signal ended.");

        // the delay again along the way: a dropout, two clocks or a chorus move it
        int worst = 0;
        if (whole)
        {
            // The signal ends as it begins, so the gear's own start is held against its own end: however much it changes the
            // sound, the two are alike to the sample. (An amp's low notes don't compare with the signal's: a cabinet's boom
            // and the room match a cycle or more away.)
            r.repeat = errorRatio (r.aligned, 0, r.aligned, at (181), at (9));
            if (r.repeat > 0.01)
            {
                const Mono first = piece (r.aligned, 0.0, 7.7), last = piece (rec, 180.0 + (double) m.lag / kRate, 180.0 + (double) m.lag / kRate + 10.2);
                const int d = latency::correlate (first, last, 0, (int) at (2.5)).lag - (int) at (1.0);
                const Mono moved = piece (rec, 181.0 + (double) (m.lag + d) / kRate, 181.0 + (double) (m.lag + d) / kRate + 7.7);
                if (d != 0 && errorRatio (first, 0, moved, 0, std::min (first.size(), moved.size())) < 0.5 * errorRatio (first, 0, r.aligned, at (181), first.size())) worst = d;
            }
        }
        else
        {
            const double len = (double) signal.size() / kRate;
            for (double t = lead + 5.0; t + 4.0 <= len; t += 3.0)
            {
                const auto s = piece (signal, t, t + 4.0);
                if (rmsOf (s) < 1.0e-3) continue;
                const auto there = piece (r.aligned, t - 0.05, t + 4.05);
                const auto w = latency::correlate (s, there, 0, (int) at (0.1));
                if (w.score < 0.03f) continue;
                const int d = w.lag - (int) at (0.05);
                // steady notes match almost as well a whole cycle away, so it has moved only if the old place is clearly worse
                const auto stay = latency::correlate (s, there, (int) at (0.05) - 3, (int) at (0.05) + 3);
                if (std::abs (d) <= 3 || stay.score > 0.9f * w.score || std::abs (sharpLag (s, there, (int) at (0.1)) - (int) at (0.05)) <= 3) continue;
                if (std::abs (d) > std::abs (worst)) worst = d;
            }
        }
        const auto delayText = juce::String (r.delay) + (r.delay == 1 ? " sample" : " samples");
        if (worst != 0)
            r.add (Check::problem, "Delay", "Moves", "The delay shifted by " + juce::String (std::abs (worst)) + (std::abs (worst) == 1 ? " sample" : " samples") + " along the way. "
                   + (loop ? whole ? "The interface may have dropped out (try a bigger buffer), or the output and the input are two devices, each with its own clock." : "The interface may have dropped out (try a bigger buffer), or a chorus or vibrato is on." : "Turn off chorus, vibrato and other moving effects."));
        else r.add (Check::good, "Delay", delayText, juce::String ("Measured, and removed from the capture.") + (r.inverted ? " It comes back upside down, which is normal for some gear." : ""));

        // the silence before the blips: what is left there is noise, and a tail that dies away is a reverb or delay
        {
            r.noiseDb = toDb (rmsOf (r.aligned, at (9.6 - start), at (9.95 - start)));
            const float playing = toDb (rmsOf (r.aligned, at (lead), r.aligned.size()));
            const float early = whole ? toDb (rmsOf (r.aligned, at (8.1), at (8.4))) : -180.0f;   // the playing ends at 7.75 s
            const float gap = playing - r.noiseDb;
            if (whole && early > r.noiseDb + 10.0f && early > playing - 50.0f)
                r.add (Check::problem, "Tail", "Rings on", "The sound rings on after the playing stops. Turn off reverb and delay: NAM can't learn them.");
            const auto v = r.noiseDb < -120.0f ? juce::String ("None") : juce::String (juce::roundToInt (r.noiseDb)) + " dB";
            if (gap < 20.0f) r.add (Check::problem, "Noise", v, "Too much hum or hiss to train on. Check the grounding, or turn the gain down.");
            else if (gap < 35.0f) r.add (Check::note, "Noise", v, "Some hum or hiss will end up in the capture. Fine for a high-gain amp.");
            else r.add (Check::good, "Noise", v, "Quiet enough to train on.");
        }

        // the same nine seconds, played at the start and at the end
        if (whole)
        {
            const auto v = juce::String (r.repeat * 100.0, r.repeat < 0.001 ? 2 : 1) + "% apart";
            if (worst != 0) {}   // said under Delay
            else if (r.repeat > 0.01) r.add (Check::problem, "Repeatability", v, loop ? "The start and the end sound different. Let the gear warm up, leave every knob alone, and turn off modulation."
                                                                                 : "The start and the end sound different. Turn off modulation, reverb and delay in the chain.");
            else r.add (Check::good, "Repeatability", r.repeat < 0.0001 ? juce::String ("Same twice") : v, "The start and the end match.");
        }

        r.bands = bandsOf (r.aligned, at (lead + 2.0), std::min (r.aligned.size(), at (lead + 40.0)));
        if (const float p = peakOf (r.aligned); p > 0.98f && ! loop)
        {
            r.gainDb = toDb (0.89 / p);
            for (auto& x : r.aligned) x *= 0.89f / p;
        }
        r.usable = ! r.anyProblem();
        return r;
    }

    // A recording from another program can begin anywhere: this finds where `sent` starts in it, and gives the recording from a
    // tenth of a second before that. `begin`: where that is in `rec`, below 0 if it was cut off. `from`, `to`: the part of
    // `sent` to look for, in seconds.
    inline Mono fromItsStart (const Mono& rec, const Mono& sent, double from, double to, long& begin)
    {
        const Mono part (sent.begin() + (long) std::min (sent.size(), at (from)), sent.begin() + (long) std::min (sent.size(), at (to)));
        const Mono there (rec.begin(), rec.begin() + (long) std::min (rec.size(), at (to + 120.0)));   // up to two minutes in
        const auto m = latency::correlate (part, there, 0, (int) std::max ((size_t) 1, there.size()) - 1);
        begin = (long) m.lag - (long) at (from) - (long) at (0.1);
        Mono v ((size_t) std::max (0L, -begin), 0.0f);
        if (begin < (long) rec.size()) v.insert (v.end(), rec.begin() + std::max (0L, begin), rec.end());
        return v;
    }
}
