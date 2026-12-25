#pragma once
// Time stretch for guitars that don't get to ring out (the end of a song): drag a take's ] past its end and the last
// chord or note keeps ringing, at the same pitch, for as long as you drag (it snaps to the beat, so it can end on a
// downbeat two bars later).
//
// How: the take's own ring is learned from its last second, like an impulse response captured from the note instead
// of a room. The sound is split into three bands (lows, mids, highs), and for each band the level at the end and how
// fast it was fading are measured. The new tail is then grown from the band's own last few hundred milliseconds:
// grains of it, each faded in and out along a Gaussian bell curve and overlapped four deep, each one placed where
// it lines up wave for wave with the one before (WSOLA), so there are no joins to hear and no pitch change. Each band fades at its own measured rate, so the highs die before the lows as
// on a real string. Electric holds its sustain longer (the amp and the drive keep it up); Acoustic fades at its
// natural rate with the highs going first. The original audio is untouched up to a short crossfade into the tail,
// and the tail finishes with a gentle fade so it ends cleanly where you let go.
//
// Dragging the ] in (shorter) lets the take ring out sooner instead: it is cropped there with a natural fade.
//
// Non-destructive: the result is a new file beside the take's own; Ctrl Z puts the old take back.
#include <juce_audio_formats/juce_audio_formats.h>
#include <random>
#include "TapeDeck.h"

namespace ringout
{
    enum Kind { electric = 0, acoustic = 1 };
    inline const char* kindName (int k) { return k == acoustic ? "Acoustic guitar" : "Electric guitar"; }

    // a two-pole low-pass (two one-poles), enough to split the ring into bands that add back up exactly
    struct Lp2
    {
        float a = 0, s1 = 0, s2 = 0;
        void set (double hz, double sr) { a = (float) std::exp (-2.0 * 3.14159265358979 * hz / sr); s1 = s2 = 0; }
        float run (float x) { s1 = x + a * (s1 - x); s2 = s1 + a * (s2 - s1); return s2; }
    };

    // the three bands of one channel: low + mid + high == x
    inline std::array<std::vector<float>, 3> bands (const float* x, int n, double sr)
    {
        std::array<std::vector<float>, 3> b;
        for (auto& v : b) v.assign ((size_t) n, 0.0f);
        Lp2 lo, hi; lo.set (300.0, sr); hi.set (2500.0, sr);
        for (int i = 0; i < n; ++i)
        {
            const float l = lo.run (x[i]), below = hi.run (x[i]);
            b[0][(size_t) i] = l;
            b[2][(size_t) i] = x[i] - below;
            b[1][(size_t) i] = below - l;
        }
        return b;
    }

    // dB per second the band was fading over [from, to) (least squares on 20 ms RMS frames), and its RMS at the end
    inline std::pair<double, double> decay (const std::vector<float>& v, int from, int to, double sr)
    {
        const int frame = std::max (16, (int) (sr * 0.02));
        std::vector<double> xs, ys;
        for (int s = from; s + frame <= to; s += frame)
        {
            double e = 0;
            for (int i = s; i < s + frame; ++i) e += (double) v[(size_t) i] * v[(size_t) i];
            const double rms = std::sqrt (e / frame);
            if (rms < 1.0e-6) continue;
            xs.push_back ((double) (s - from) / sr);
            ys.push_back (20.0 * std::log10 (rms));
        }
        double endRms = 0;
        {
            const int m = std::min (to - from, (int) (sr * 0.05));
            double e = 0;
            for (int i = to - m; i < to; ++i) e += (double) v[(size_t) i] * v[(size_t) i];
            endRms = std::sqrt (e / std::max (1, m));
        }
        if (xs.size() < 3) return { -6.0, endRms };
        double mx = 0, my = 0;
        for (size_t i = 0; i < xs.size(); ++i) { mx += xs[i]; my += ys[i]; }
        mx /= (double) xs.size(); my /= (double) xs.size();
        double num = 0, den = 0;
        for (size_t i = 0; i < xs.size(); ++i) { num += (xs[i] - mx) * (ys[i] - my); den += (xs[i] - mx) * (xs[i] - mx); }
        return { den > 0 ? num / den : -6.0, endRms };
    }

    // in: the take's audio (channels x n). Returns it lengthened (or shortened) to newLen samples.
    inline juce::AudioBuffer<float> stretch (const juce::AudioBuffer<float>& in, double sr, int newLen, int kind, uint32_t seed = 1234)
    {
        const int n = in.getNumSamples(), chans = in.getNumChannels();
        juce::AudioBuffer<float> out (chans, std::max (1, newLen));
        out.clear();
        if (n < 64 || newLen < 64) return out;

        if (newLen <= n)
        {
            // shorter: let it ring out sooner, with a natural (equal power) fade over the last part
            const int fade = std::min (newLen, std::max ((int) (sr * 0.2), newLen * 2 / 5));
            for (int c = 0; c < chans; ++c)
                for (int i = 0; i < newLen; ++i)
                {
                    const int k = i - (newLen - fade);
                    const float g = k <= 0 ? 1.0f : std::cos ((float) k / (float) fade * 1.5707963f);
                    out.setSample (c, i, in.getSample (c, i) * g);
                }
            return out;
        }

        const int join = n;                                                   // the tail grows from where the take ended
        const int grain = std::max (256, (int) (sr * 0.12));                 // 120 ms grains,
        const int hop = grain / 4;                                            // four deep
        const int xfade = std::min (n / 2, grain);                           // the tail takes over across one grain
        const int analyse = std::min (n - 1, (int) (sr * 1.0));              // the last second: how it was fading
        const int source = std::clamp ((int) (sr * 0.45), grain * 2, std::max (grain * 2, n - 1));   // what it sounds like
        const int lo = std::max (0, join - source), hi = join - grain;       // where grains may come from
        const int tailLen = newLen - (join - xfade);
        if (hi <= lo) return out;

        // Gaussian bell windows, overlapped four deep; the overlap is divided out, so the level stays steady
        std::vector<float> win ((size_t) grain);
        for (int i = 0; i < grain; ++i)
        {
            const double t = ((double) i - (grain - 1) * 0.5) / (grain / 6.0);
            win[(size_t) i] = (float) std::exp (-0.5 * t * t);
        }

        // Where each grain comes from: chosen once (on the channels' sum) and used for every channel and band, so the
        // stereo image and the bands stay together. Each grain is the spot near a random point of the last moments that
        // best lines up, wave for wave, with how the previous grain would have carried on (WSOLA), so the partials
        // keep their pitch and phase and the chord doesn't warble; the random points keep it from looping audibly.
        std::vector<float> mono ((size_t) n, 0.0f);
        for (int c = 0; c < chans; ++c) { const float* x = in.getReadPointer (c); for (int i = 0; i < n; ++i) mono[(size_t) i] += x[i]; }
        std::mt19937 rng (seed);
        std::uniform_int_distribution<int> pick (lo, hi);
        const int tol = std::max (32, (int) (sr * 0.013));     // a little more than the lowest string's period
        const int L = grain - hop;                              // the overlap each grain must match
        const int step = sr > 60000 ? 4 : 2;                    // compare every other sample (enough for the match)
        std::vector<int> starts;
        int prev = join - grain;                                // the first grain is the take's own last moment
        starts.push_back (prev);
        for (int g = 1; (g - 1) * hop < tailLen + grain; ++g)
        {
            const int want = prev + hop;                        // where the previous grain naturally carries on
            const int target = pick (rng);
            int best = target; double bestScore = -1.0e30;
            for (int p = std::max (lo, target - tol); p <= std::min (hi, target + tol); ++p)
            {
                double xy = 0, yy = 0;
                for (int i = 0; i < L && want + i < n && p + i < n; i += step)
                {
                    const double a = mono[(size_t) (want + i)], b = mono[(size_t) (p + i)];
                    xy += a * b; yy += b * b;
                }
                const double score = xy / std::sqrt (yy + 1.0e-12);
                if (score > bestScore) { bestScore = score; best = p; }
            }
            starts.push_back (best);
            prev = best;
        }
        std::vector<float> wsum ((size_t) tailLen + (size_t) grain, 0.0f);
        for (size_t g = 0; g < starts.size(); ++g)
            for (int i = 0; i < grain && (int) g * hop + i < (int) wsum.size(); ++i) wsum[(size_t) ((int) g * hop + i)] += win[(size_t) i];

        std::vector<float> tail ((size_t) tailLen + (size_t) grain);
        for (int c = 0; c < chans; ++c)
        {
            const auto b = bands (in.getReadPointer (c), n, sr);
            std::fill (tail.begin(), tail.end(), 0.0f);
            for (int band = 0; band < 3; ++band)
            {
                auto [slope, endRms] = decay (b[(size_t) band], n - analyse, n, sr);
                // a ring decays: never let it grow, and never let it hang forever
                slope = std::clamp (slope, -60.0, -1.5);
                if (kind == electric) slope *= band == 2 ? 0.7 : 0.45;          // the amp keeps it singing
                else if (band == 2) slope *= 1.35;                               // acoustic: the highs go first
                std::vector<float> grown ((size_t) tailLen + (size_t) grain, 0.0f);
                for (size_t g = 0; g < starts.size(); ++g)
                {
                    const int at = (int) g * hop, from = starts[g];
                    for (int i = 0; i < grain && at + i < (int) grown.size(); ++i)
                        grown[(size_t) (at + i)] += b[(size_t) band][(size_t) (from + i)] * win[(size_t) i];
                }
                for (size_t i = 0; i < grown.size(); ++i) grown[i] /= std::max (1.0e-3f, wsum[i]);
                // the level as the original left it (measured where the tail takes over), then the fade it was on
                double e = 0; const int m = std::min ((int) (sr * 0.1), tailLen - xfade);
                for (int i = xfade; i < xfade + m; ++i) e += (double) grown[(size_t) i] * grown[(size_t) i];
                const double gRms = std::sqrt (e / std::max (1, m));
                const float level = gRms > 1.0e-9 ? (float) std::min (2.0, endRms / gRms) : 0.0f;
                const double hold = kind == electric ? 0.25 : 0.0;   // seconds
                for (int i = 0; i < tailLen; ++i)
                {
                    const double secs = std::max (0.0, (double) (i - xfade) / sr - hold);
                    const float env = (float) std::pow (10.0, slope * secs / 20.0);
                    // through the crossfade the grains are the take's own audio: blend the level in with it
                    const float lv = i < xfade ? 1.0f + (level - 1.0f) * (float) i / (float) xfade : level;
                    tail[(size_t) i] += grown[(size_t) i] * lv * env;
                }
            }
            // the original up to the crossfade, then the tail; a gentle fade at the very end
            auto* o = out.getWritePointer (c);
            const float* x = in.getReadPointer (c);
            for (int i = 0; i < join - xfade; ++i) o[i] = x[i];
            const int endFade = std::min (tailLen, std::max ((int) (sr * 0.15), tailLen / 6));
            for (int i = 0; i < tailLen; ++i)
            {
                const int at = join - xfade + i;
                if (at >= newLen) break;
                float y = tail[(size_t) i];
                if (i < xfade)
                {
                    const float t = (float) i / (float) xfade * 1.5707963f;
                    y = x[at] * std::cos (t) * std::cos (t) + y * std::sin (t) * std::sin (t);   // the same sound: a linear blend
                }
                const int k = i - (tailLen - endFade);
                if (k > 0) y *= std::cos ((float) k / (float) endFade * 1.5707963f);
                o[at] = y;
            }
        }
        return out;
    }

    // the take lengthened (or shortened) to newLen samples on the tape, as a new file beside its own; one Ctrl Z
    inline bool stretchTake (TapeDeck& deck, TapeTrack& tr, const Take* t, int64_t newLen, int kind, juce::String& err)
    {
        if (t == nullptr || newLen < 64) return false;
        auto reader = deck.openReader (t->file);
        if (reader == nullptr) { err = "Could not read " + t->file.getFileName(); return false; }
        const double sr = reader->sampleRate;
        const int n = (int) t->length, chans = std::max (1, (int) reader->numChannels);
        if (newLen > (int64_t) sr * 600) { err = "That is longer than ten minutes"; return false; }
        juce::AudioBuffer<float> in (chans, n);
        reader->read (&in, 0, n, t->offset, true, true);
        const auto out = stretch (in, sr, (int) newLen, kind);
        const auto file = t->file.getParentDirectory().getNonexistentChildFile (t->file.getFileNameWithoutExtension() + " ring out", ".wav", true);
        {
            juce::WavAudioFormat wav;
            auto os = std::make_unique<juce::FileOutputStream> (file);
            if (! os->openedOk()) { err = "Could not write " + file.getFileName(); return false; }
            const int bits = reader->bitsPerSample == 16 || reader->bitsPerSample == 32 ? (int) reader->bitsPerSample : 24;
            std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (os.get(), sr, (unsigned int) chans, bits, {}, 0));
            if (w == nullptr) { err = "Could not write " + file.getFileName(); return false; }
            os.release();
            w->writeFromAudioSampleBuffer (out, 0, out.getNumSamples());
        }
        auto fresh = deck.restoreTake (file, t->start, 0, out.getNumSamples(), std::min (t->fadeIn, (int64_t) out.getNumSamples() / 2), 0, t->muted.load());
        if (fresh == nullptr) { err = "Could not read back " + file.getFileName(); return false; }
        fresh->gain = t->gain;
        fresh->fadeInCurve = t->fadeInCurve;
        deck.replaceTake (tr, t, { fresh });
        return true;
    }
}
