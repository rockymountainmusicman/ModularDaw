#pragma once

// Groove: finds the hits in a recording (onsets), the tempo and time signature they imply, and quantizes audio by
// cutting takes just before each hit and moving the pieces onto the grid.
#include <juce_audio_formats/juce_audio_formats.h>
#include "TapeDeck.h"
#include "Latency.h"
#include <algorithm>
#include <cmath>
#include <numeric>
#include <limits>

namespace groove
{
    constexpr int kHop = 256;

    // onset strength per hop: how much louder each moment is than just before it (log energy, rises only)
    inline std::vector<float> onsetEnvelope (const std::vector<float>& x)
    {
        const int frames = (int) (x.size() / kHop);
        std::vector<float> e ((size_t) std::max (0, frames)), d (e.size(), 0.0f);
        for (int f = 0; f < frames; ++f)
        {
            double s = 0;
            for (int i = 0; i < kHop; ++i) { const float v = x[(size_t) (f * kHop + i)]; s += (double) v * v; }
            e[(size_t) f] = (float) std::log10 (1e-10 + s / kHop);
        }
        for (size_t f = 2; f < e.size(); ++f) d[f] = std::max (0.0f, e[f] - std::max (e[f - 1], e[f - 2] - 0.05f));
        return d;
    }

    // the hits: sample positions inside x, at least minGapMs apart, above a threshold that follows the music
    inline std::vector<int64_t> onsets (const std::vector<float>& x, double sr, double sensitivity = 0.5, double minGapMs = 60)
    {
        const auto d = onsetEnvelope (x);
        std::vector<int64_t> out;
        if (d.size() < 8) return out;
        const int win = std::max (4, (int) (0.4 * sr / kHop));
        const int gap = std::max (1, (int) (minGapMs * 0.001 * sr / kHop));
        float peak = *std::max_element (d.begin(), d.end());
        if (peak <= 0) return out;
        int last = -gap;
        for (int f = 1; f + 1 < (int) d.size(); ++f)
        {
            // local mean around the frame
            double m = 0; int c = 0;
            for (int k = std::max (0, f - win); k < std::min ((int) d.size(), f + win); ++k) { m += d[(size_t) k]; ++c; }
            m /= std::max (1, c);
            const float th = (float) (m * (1.6 - sensitivity) + peak * 0.12 * (1.0 - sensitivity));
            if (d[(size_t) f] > th && d[(size_t) f] >= d[(size_t) f - 1] && d[(size_t) f] >= d[(size_t) f + 1] && f - last >= gap)
            {
                // the exact start: back from the frame to where the sound starts rising
                const int64_t centre = (int64_t) f * kHop;
                const int64_t from = std::max<int64_t> (0, centre - 2 * kHop), to = std::min<int64_t> ((int64_t) x.size(), centre + kHop);
                float local = 0;
                for (int64_t i = from; i < to; ++i) local = std::max (local, std::abs (x[(size_t) i]));
                int64_t at = from;
                for (int64_t i = from; i < to; ++i) if (std::abs (x[(size_t) i]) > local * 0.15f) { at = i; break; }
                out.push_back (at);
                last = f;
            }
        }
        return out;
    }

    struct Tempo { double bpm = 0; int beatsPerBar = 4; double confidence = 0; double alt = 0; int64_t downbeat = -1; };   // downbeat: sample of the first bar line

    // the tempo from how the hits repeat (autocorrelation of the onset strength, leaning towards 70-160 BPM), and the
    // time signature from whether the strong beats come every 3 or every 4
    inline Tempo detectTempo (const std::vector<float>& x, double sr)
    {
        Tempo t;
        const auto d = onsetEnvelope (x);
        const double fps = sr / kHop;
        if (d.size() < (size_t) (fps * 4)) return t;   // under four seconds: too little to tell
        const int minLag = (int) (fps * 60.0 / 200.0), maxLag = (int) (fps * 60.0 / 55.0);
        std::vector<double> ac ((size_t) maxLag + 2, 0.0);
        const double mean = std::accumulate (d.begin(), d.end(), 0.0) / (double) d.size();
        std::vector<double> z (d.size());
        for (size_t i = 0; i < d.size(); ++i) z[i] = d[i] - mean;
        double zero = 0; for (auto v : z) zero += v * v;
        if (zero <= 0) return t;
        for (int lag = minLag; lag <= maxLag + 1; ++lag)
        {
            double s = 0;
            for (size_t i = (size_t) lag; i < z.size(); ++i) s += z[i] * z[i - (size_t) lag];
            ac[(size_t) lag] = s / zero;
        }
        int best = minLag; double bestScore = -1e9;
        for (int lag = minLag; lag <= maxLag; ++lag)
        {
            const double bpm = 60.0 * fps / lag;
            const double w = std::exp (-0.5 * std::pow (std::log2 (bpm / 110.0) / 0.9, 2.0));   // prefer the middle tempos
            // a beat period also repeats at twice its length: count that in
            const double two = 2 * lag <= maxLag + 1 ? ac[(size_t) (2 * lag)] : 0.0;
            const double score = (ac[(size_t) lag] + 0.5 * two) * w;
            if (score > bestScore) { bestScore = score; best = lag; }
        }
        // between frames: a parabola through the peak and its neighbours
        double lag = best;
        if (best > minLag && best < maxLag)
        {
            const double a = ac[(size_t) best - 1], b = ac[(size_t) best], c = ac[(size_t) best + 1];
            const double den = a - 2 * b + c;
            if (std::abs (den) > 1e-12) lag += 0.5 * (a - c) / den;
        }
        t.bpm = 60.0 * fps / lag;
        t.confidence = std::clamp (ac[(size_t) best] * 2.5, 0.0, 1.0);
        t.alt = t.bpm < 100 ? t.bpm * 2 : t.bpm / 2;

        // meter: line the beats up with the strongest phase, then see whether 3 or 4 beats make the clearer bar
        const double period = lag;
        const int beats = (int) ((double) d.size() / period);
        double bestPhase = 0, bestSum = -1;
        for (int p = 0; p < (int) period; ++p)
        {
            double s = 0;
            for (int k = 0; k < beats; ++k) { const int f = (int) std::lround (p + k * period); if (f < (int) d.size()) s += d[(size_t) f]; }
            if (s > bestSum) { bestSum = s; bestPhase = p; }
        }
        // how loud each beat is (the peak level just after it: accents are louder, whatever the rise looked like)
        std::vector<double> beatStrength ((size_t) std::max (0, beats));
        for (int k = 0; k < beats; ++k)
        {
            const int64_t f = (int64_t) std::lround (bestPhase + k * period);
            const int64_t a = std::max<int64_t> (0, (f - 1) * kHop), b = std::min<int64_t> ((int64_t) x.size(), (f + 3) * kHop);
            float pk = 0;
            for (int64_t i = a; i < b; ++i) pk = std::max (pk, std::abs (x[(size_t) i]));
            beatStrength[(size_t) k] = pk;
        }
        auto contrast = [&] (int per, int* phase)
        {
            double best = 0;
            for (int ph = 0; ph < per; ++ph)
            {
                double on = 0, off = 0; int no = 0, nf = 0;
                for (int k = 0; k < beats; ++k) { if (k % per == ph) { on += beatStrength[(size_t) k]; ++no; } else { off += beatStrength[(size_t) k]; ++nf; } }
                if (no > 0 && nf > 0 && off > 0 && (on / no) / (off / nf) > best) { best = (on / no) / (off / nf); if (phase != nullptr) *phase = ph; }
            }
            return best;
        };
        int ph3 = 0, ph4 = 0;
        const double c3 = contrast (3, &ph3), c4 = contrast (4, &ph4);
        t.beatsPerBar = c3 > c4 * 1.12 ? 3 : 4;   // 4/4 unless three is clearly stronger
        // the first bar line: the first accented beat, found to the sample from the hits near it
        const int ph = t.beatsPerBar == 3 ? ph3 : ph4;
        const int64_t guess = (int64_t) std::lround ((bestPhase + ph * period) * kHop);
        t.downbeat = guess;
        const auto hits = onsets (x, sr);
        int64_t near = (int64_t) (0.3 * period * kHop);   // the beat grid drifts a little over a long take: the nearest hit
        for (auto h : hits) if (std::abs (h - guess) < near) { near = std::abs (h - guess); t.downbeat = h; }

        // the exact tempo: a straight line through the hits that fall on beats (beat number against time), which
        // averages out a loose player better than the autocorrelation can
        const double beatLen = period * kHop;
        double sn = 0, st = 0, snn = 0, snt = 0; int cnt = 0;
        double prevLen = beatLen;
        for (int pass = 0; pass < 2; ++pass)
        {
            sn = st = snn = snt = 0; cnt = 0;
            for (auto h : hits)
            {
                const double n = std::round ((double) (h - t.downbeat) / prevLen);
                const double off = (double) (h - t.downbeat) - n * prevLen;
                if (std::abs (off) > 0.2 * prevLen) continue;   // off-beat hits (eighths, fills) don't count
                sn += n; st += (double) h; snn += n * n; snt += n * (double) h; ++cnt;
            }
            const double den = cnt * snn - sn * sn;
            if (cnt < 8 || den <= 0) break;
            const double slope = (cnt * snt - sn * st) / den;
            if (slope > 0.9 * beatLen && slope < 1.1 * beatLen) { prevLen = slope; t.bpm = 60.0 * sr / slope; }
        }
        t.alt = t.bpm < 100 ? t.bpm * 2 : t.bpm / 2;
        return t;
    }

    // a tempo within a quarter of a BPM of a whole number is that number (a click track or a drum machine); otherwise
    // one decimal place
    inline double tidyBpm (double bpm)
    {
        const double whole = std::round (bpm);
        return std::abs (bpm - whole) < 0.25 ? whole : std::round (bpm * 10.0) / 10.0;
    }

    // audio of a take, mono, at most maxSeconds from its start (read from its file in pieces, never the playing reader)
    inline std::vector<float> takeAudio (const Take& t, double sr, double maxSeconds)
    {
        std::vector<float> v;
        const int64_t n = std::min<int64_t> (t.length, (int64_t) (maxSeconds * sr));
        if (n <= 0) return v;
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> rd (wav.createReaderFor (t.file.createInputStream().release(), true));
        if (rd == nullptr) return v;
        const int ch = (int) std::max (1u, rd->numChannels), block = 1 << 16;
        juce::AudioBuffer<float> b (ch, block);
        v.assign ((size_t) n, 0.0f);
        for (int64_t at = 0; at < n; at += block)
        {
            const int len = (int) std::min<int64_t> (block, n - at);
            rd->read (&b, 0, len, t.offset + at, true, true);
            for (int c = 0; c < ch; ++c)
            {
                const float* src = b.getReadPointer (c);
                for (int i = 0; i < len; ++i) v[(size_t) (at + i)] += src[i] / (float) ch;
            }
        }
        return v;
    }

    // what quantize would do to a take: where it cuts (tape positions, the first one is the take's own start) and how
    // far each piece moves
    struct Piece { int64_t start, shift; };
    // the same for a stretch of tape from start to end (hits counted from start): one take, or several played together
    inline std::vector<Piece> planSpan (int64_t spanStart, int64_t spanEnd, const std::vector<int64_t>& hits, double sr, double bpm,
                                        double division, double strength, int64_t gridOrigin = 0);
    inline std::vector<Piece> plan (const Take& take, const std::vector<int64_t>& hits, double sr, double bpm, double division,
                                    double strength, int64_t gridOrigin = 0)
    {
        return planSpan (take.start, take.end(), hits, sr, bpm, division, strength, gridOrigin);
    }
    inline std::vector<Piece> planSpan (int64_t spanStart, int64_t spanEnd, const std::vector<int64_t>& hits, double sr, double bpm,
                                        double division, double strength, int64_t gridOrigin)
    {
        struct { int64_t start; int64_t e; int64_t end() const { return e; } } take { spanStart, spanEnd };
        std::vector<Piece> p { { take.start, 0 } };
        if (bpm <= 0 || division <= 0) return p;
        const double step = sr * 60.0 / bpm * division;
        const int64_t pre = (int64_t) (0.003 * sr);
        int64_t lastTarget = std::numeric_limits<int64_t>::min();
        for (auto h : hits)
        {
            const int64_t onTape = take.start + h;
            const int64_t target = gridOrigin + (int64_t) std::llround (std::round ((double) (onTape - gridOrigin) / step) * step);
            if (target <= lastTarget) continue;   // two hits on one grid line: the second stays with the first
            lastTarget = target;
            const int64_t shift = (int64_t) std::llround ((double) (target - onTape) * std::clamp (strength, 0.0, 1.0));
            const int64_t at = std::max<int64_t> (take.start, onTape - pre);
            if (at <= p.back().start + 64) { p.back().shift = shift; continue; }   // right at the start of the piece
            if (at >= take.end() - 64) break;
            p.push_back ({ at, shift });
        }
        return p;
    }

    inline int cutPieces (TapeDeck& deck, TapeTrack& tr, const Take* take, const std::vector<Piece>& pieces, double sr);

    // cuts a take just before each hit and moves the pieces towards the grid (strength 1 = all the way); the pieces
    // replace the take in one go, so the whole job is one undo step. Returns how many pieces moved.
    inline int quantize (TapeDeck& deck, TapeTrack& tr, const Take* take, double sr, double bpm, double division, double strength,
                         double sensitivity = 0.5, int64_t gridOrigin = 0)
    {
        if (take == nullptr || bpm <= 0 || TapeDeck::indexOf (tr, take) < 0) return 0;
        const auto x = takeAudio (*take, sr, 600.0);
        const auto pieces = plan (*take, onsets (x, sr, sensitivity), sr, bpm, division, strength, gridOrigin);
        if (pieces.size() < 2 && pieces.front().shift == 0) return 0;
        deck.remember();
        return cutPieces (deck, tr, take, pieces, sr);
    }

    // cuts one take at the pieces' starts (tape positions) and moves each piece by its shift. No undo step of its own.
    inline int cutPieces (TapeDeck& deck, TapeTrack& tr, const Take* take, const std::vector<Piece>& pieces, double sr)
    {
        const int64_t fade = (int64_t) (0.002 * sr), minMove = (int64_t) (0.0005 * sr);
        // the pieces alternate between two readers: neighbours overlap a little once moved, and a reader reads well
        // only one place at a time
        std::shared_ptr<juce::AudioFormatReader> readers[2] = { take->reader, deck.openReader (take->file) };
        if (readers[1] == nullptr) readers[1] = take->reader;
        std::vector<TapeDeck::TakePtr> out;
        int moved = 0;
        for (size_t i = 0; i < pieces.size(); ++i)
        {
            const int64_t from = pieces[i].start, to = i + 1 < pieces.size() ? pieces[i + 1].start : take->end();
            auto c = deck.copyOf (*take);
            c->start = std::max<int64_t> (0, from + pieces[i].shift);
            c->offset = take->offset + (from - take->start) + (c->start - (from + pieces[i].shift));
            c->length = to - from - (c->start - (from + pieces[i].shift));
            c->fadeIn = i == 0 ? std::min<int64_t> (take->fadeIn, c->length / 2) : std::min<int64_t> (fade, c->length / 2);
            c->fadeOut = i + 1 == pieces.size() ? std::min<int64_t> (take->fadeOut, c->length / 2) : std::min<int64_t> (fade, c->length / 2);
            c->reader = readers[i % 2];
            if (c->length <= 0) continue;
            if (std::abs (pieces[i].shift) >= minMove) ++moved;
            out.push_back (c);
        }
        deck.replaceTake (tr, take, out);
        return moved;
    }

    // A drum kit on several mics (or any parts played together): the hits are found in all of them summed, and every
    // take is cut at the same places and moved by the same amounts, so the mics stay in step and in phase with each
    // other. One undo step. Returns how many hits moved.
    inline int quantizeTogether (TapeDeck& deck, const std::vector<std::pair<TapeTrack*, const Take*>>& takes, double sr, double bpm,
                                 double division, double strength, double sensitivity = 0.5, int64_t gridOrigin = 0)
    {
        if (takes.empty() || bpm <= 0) return 0;
        int64_t s0 = std::numeric_limits<int64_t>::max(), s1 = 0;
        for (auto& [tr, t] : takes)
        {
            if (tr == nullptr || t == nullptr || TapeDeck::indexOf (*tr, t) < 0) return 0;
            s0 = std::min (s0, t->start); s1 = std::max (s1, t->end());
        }
        const int64_t maxLen = (int64_t) (600.0 * sr);
        s1 = std::min (s1, s0 + maxLen);
        std::vector<float> mix ((size_t) std::max<int64_t> (0, s1 - s0), 0.0f);
        for (auto& [tr, t] : takes)
        {
            const auto x = takeAudio (*t, sr, 600.0);
            const int64_t at = t->start - s0;
            for (size_t i = 0; i < x.size() && at + (int64_t) i < (int64_t) mix.size(); ++i) mix[(size_t) (at + (int64_t) i)] += x[i];
        }
        const auto span = planSpan (s0, s1, onsets (mix, sr, sensitivity), sr, bpm, division, strength, gridOrigin);
        if (span.size() < 2 && span.front().shift == 0) return 0;
        deck.remember();
        int moved = 0;
        for (auto& [tr, t] : takes)
        {
            // this take's share of the cuts: the piece it starts in, then every cut inside it
            std::vector<Piece> mine;
            int64_t shiftAtStart = 0;
            for (auto& p : span) if (p.start <= t->start) shiftAtStart = p.shift;
            mine.push_back ({ t->start, shiftAtStart });
            for (auto& p : span)
                if (p.start > t->start + 64 && p.start < t->end() - 64) mine.push_back (p);
            moved = std::max (moved, cutPieces (deck, *tr, t, mine, sr));
        }
        return moved;
    }
}
