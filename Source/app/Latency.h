#pragma once

// Smart latency correction. None of it guesses: each part measures, by matching one signal against another
// (cross-correlation, through an FFT), and reports how sure the match is.
//   Loopback calibration  a train of short noise bursts goes out of an output and back in through an input (a cable,
//                         or a mic held to a speaker); the delay between what went out and what came back is the
//                         interface's real round trip, and new takes are moved earlier by it (plus the console's own
//                         plugin delay), so what you play lands where you heard it.
//   Plugin check          a copy of each VST3 insert gets the same bursts offline; a plugin whose sound comes out
//                         later or earlier than the latency it reports gets corrected (the graph then compensates the
//                         real figure). The plugin that is playing is never touched.
//   Take alignment        selected takes are lined up with the top one by their waveforms, to the sample; a take that
//                         matches best upside down gets its track's phase (Ø) switched.
#include "InsertHost.h"
#include <juce_dsp/juce_dsp.h>

namespace latency
{
    struct Match
    {
        int lag = 0;            // samples: other is this much later than ref (negative: earlier)
        float score = 0.0f;     // normalized correlation at the lag, 0 to 1 (1: the same shape exactly)
        bool inverted = false;  // the best match is upside down
        bool found() const { return score >= 0.2f; }
    };

    // finds the lag in [minLag, maxLag] where other best matches ref
    inline Match correlate (const std::vector<float>& ref, const std::vector<float>& other, int minLag, int maxLag)
    {
        Match m;
        if (ref.empty() || other.empty() || maxLag < minLag) return m;
        const size_t len = std::max (ref.size(), other.size()) + (size_t) std::max (std::abs (minLag), std::abs (maxLag));
        int order = 1;
        while ((size_t) (1 << order) < len) ++order;
        const int n = 1 << order;
        juce::dsp::FFT fft (order);
        std::vector<float> a ((size_t) n * 2, 0.0f), b ((size_t) n * 2, 0.0f);
        std::copy (ref.begin(), ref.end(), a.begin());
        std::copy (other.begin(), other.end(), b.begin());
        fft.performRealOnlyForwardTransform (a.data());
        fft.performRealOnlyForwardTransform (b.data());
        for (int k = 0; k < n; ++k)   // conj (A) * B
        {
            const float ar = a[(size_t) (2 * k)], ai = a[(size_t) (2 * k + 1)], br = b[(size_t) (2 * k)], bi = b[(size_t) (2 * k + 1)];
            a[(size_t) (2 * k)] = ar * br + ai * bi;
            a[(size_t) (2 * k + 1)] = ar * bi - ai * br;
        }
        fft.performRealOnlyInverseTransform (a.data());
        float best = -1.0f;
        for (int lag = minLag; lag <= maxLag; ++lag)
        {
            const float v = a[(size_t) ((lag % n + n) % n)];
            if (std::abs (v) > best) { best = std::abs (v); m.lag = lag; m.inverted = v < 0; }
        }
        // the score, worked out directly where the two overlap at that lag
        double dot = 0, ea = 0, eb = 0;
        for (size_t i = 0; i < ref.size(); ++i)
        {
            const long j = (long) i + m.lag;
            if (j < 0 || j >= (long) other.size()) continue;
            dot += (double) ref[i] * other[(size_t) j]; ea += (double) ref[i] * ref[i]; eb += (double) other[(size_t) j] * other[(size_t) j];
        }
        m.score = (ea > 0 && eb > 0) ? (float) (std::abs (dot) / std::sqrt (ea * eb)) : 0.0f;
        return m;
    }

    // the test signal: bursts of windowed noise (always the same noise, so a measurement can be repeated)
    inline std::vector<float> pingTrain (double sr, int pings, double spacingSeconds, double leadSeconds = 0.1)
    {
        const int burst = std::max (64, (int) (sr * 0.004)), spacing = (int) (sr * spacingSeconds), lead = (int) (sr * leadSeconds);
        std::vector<float> v ((size_t) (lead + pings * spacing), 0.0f);
        juce::Random rng (20261221);
        for (int p = 0; p < pings; ++p)
            for (int i = 0; i < burst; ++i)
            {
                const float w = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) (burst - 1));
                v[(size_t) (lead + p * spacing + i)] = 0.5f * w * (rng.nextFloat() * 2.0f - 1.0f);
            }
        return v;
    }

    // ---- loopback: plays the ping train out of one output and records one input, on the audio thread ----
    class LoopbackProbe
    {
    public:
        // message thread; the app then hands every audio block to process() until finished()
        void start (int outChannel, int inChannel, double sampleRate)
        {
            sr = sampleRate;
            out = outChannel; in = inChannel;
            sent = pingTrain (sr, kPings, 0.5);
            got.assign (sent.size() + (size_t) (sr * kMaxSeconds), 0.0f);
            pos = 0;
            peakIn = 0.0f;
            running = true;
        }
        bool active() const { return running.load(); }
        bool finished() const { return ! running.load() && pos > 0; }
        void cancel() { running = false; pos = 0; }

        // audio thread: replaces the block's output (silence everywhere but the test output)
        void process (const float* const* inputs, int numIn, float* const* outputs, int numOut, int n)
        {
            for (int c = 0; c < numOut; ++c) if (outputs[c] != nullptr) std::memset (outputs[c], 0, sizeof (float) * (size_t) n);
            if (! running.load()) return;
            const size_t p0 = pos.load();
            for (int i = 0; i < n; ++i)
            {
                const size_t p = p0 + (size_t) i;
                if (p >= got.size()) { running = false; break; }
                if (out < numOut && outputs[out] != nullptr) outputs[out][i] = p < sent.size() ? sent[p] : 0.0f;
                const float x = (in < numIn && inputs[in] != nullptr) ? inputs[in][i] : 0.0f;
                got[p] = x;
                peakIn = std::max (peakIn.load(), std::abs (x));
            }
            pos = p0 + (size_t) n;
        }

        // message thread, once finished: the round trip in samples
        Match result() const { return correlate (sent, got, 0, (int) (sr * kMaxSeconds)); }
        float inputPeak() const { return peakIn.load(); }

        static constexpr int kPings = 5;
        static constexpr double kMaxSeconds = 1.0;   // the longest round trip it looks for

    private:
        double sr = 48000.0;
        int out = 0, in = 0;
        std::vector<float> sent, got;
        std::atomic<size_t> pos { 0 };
        std::atomic<bool> running { false };
        std::atomic<float> peakIn { 0.0f };
    };

    // ---- the plugin check: a copy of the unit, run offline on the ping train ----
    struct PluginCheck { juce::String name; int reported = 0, measured = 0; Match match; bool ok = false; juce::String note; };

    inline PluginCheck measure (InsertHost& host, const Vst3Unit& unit, double sr, int block)
    {
        PluginCheck r;
        r.name = unit.name();
        r.reported = unit.reportedLatency();
        auto x = host.saveUnit (unit, {});
        juce::String err;
        auto copy = host.makeVst3 (*x, sr, block, err);
        if (copy == nullptr) { r.note = "could not open a copy to test: " + err; return r; }
        copy->prepare (sr, block);
        const auto ping = pingTrain (sr, 3, 0.5, 0.25);
        const int total = (int) ping.size() + (int) (sr * 2.0);
        std::vector<float> outL ((size_t) total, 0.0f), l ((size_t) block), rr ((size_t) block);
        for (int done = 0; done < total; done += block)
        {
            const int n = std::min (block, total - done);
            for (int i = 0; i < n; ++i) { const size_t p = (size_t) (done + i); l[(size_t) i] = rr[(size_t) i] = p < ping.size() ? ping[p] : 0.0f; }
            copy->process (l.data(), rr.data(), n);
            for (int i = 0; i < n; ++i) outL[(size_t) (done + i)] = 0.5f * (l[(size_t) i] + rr[(size_t) i]);
        }
        // reported latency can change once it runs
        r.reported = copy->reportedLatency();
        r.match = correlate (ping, outL, 0, (int) (sr * 1.5));
        if (! r.match.found()) { r.note = "can't tell (it changes the sound too much to match: a reverb, delay or generator?)"; return r; }
        r.measured = r.match.lag;
        r.ok = std::abs (r.measured - r.reported) <= 1;
        return r;
    }

    // ---- take alignment ----
    // the take's audio at tape positions [from, to), mixed to mono, read from its file (never the playing reader)
    inline std::vector<float> readTake (const Take& t, int64_t from, int64_t to)
    {
        std::vector<float> v;
        from = std::max (from, t.start); to = std::min (to, t.end());
        if (to <= from) return v;
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> rd (wav.createReaderFor (t.file.createInputStream().release(), true));
        if (rd == nullptr) return v;
        const int n = (int) (to - from), ch = (int) std::max (1u, rd->numChannels);
        juce::AudioBuffer<float> b (ch, n);
        rd->read (&b, 0, n, t.offset + (from - t.start), true, true);
        v.assign ((size_t) n, 0.0f);
        for (int c = 0; c < ch; ++c) for (int i = 0; i < n; ++i) v[(size_t) i] += b.getSample (c, i) / (float) ch;
        return v;
    }

    // how far `other` must move (in samples, negative = earlier) to line up with `ref`, from where they overlap
    inline Match alignment (const Take& ref, const Take& other, double sr, double maxSeconds = 0.25, double windowSeconds = 12.0)
    {
        const int64_t maxLag = (int64_t) (sr * maxSeconds);
        const int64_t a = std::max (ref.start, other.start - maxLag);
        const int64_t b = std::min ({ ref.end(), other.end() + maxLag, a + (int64_t) (sr * windowSeconds) });
        if (b - a < (int64_t) (sr * 0.05)) return {};
        const auto r = readTake (ref, a, b);
        // other read over the same stretch, padded by the search range on both sides
        std::vector<float> o ((size_t) (b - a + 2 * maxLag), 0.0f);
        const auto part = readTake (other, a - maxLag, b + maxLag);
        const int64_t partFrom = std::max (a - maxLag, other.start);
        for (size_t i = 0; i < part.size(); ++i) o[(size_t) (partFrom - (a - maxLag)) + i] = part[i];
        auto m = correlate (r, o, 0, (int) (2 * maxLag));
        m.lag -= (int) maxLag;
        return m;
    }
}
