#pragma once

// Note tools for the piano roll, kept apart from the drawing so they can be tested. Each works on a clip's notes and
// a selection (one flag per note); an empty selection means "every note". The finders (doubled notes, thinning,
// quiet notes) give back a selection: you see what they found and press Delete, or change it, before anything goes.
//
// Smart quantize looks at the notes before it moves them: it finds the grid they were played on (straight or
// triplet, 1/4 to 1/32), whether the off-beats swing and by how much, and keeps chords and flams together, then moves
// each note part of the way (the strength). It is an analysis of the timing, not a trained model.
#include "MidiTrack.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <random>
#include <set>
#include <vector>

namespace miditools
{
    using Selection = std::vector<char>;

    inline bool any (const Selection& s) { return std::find (s.begin(), s.end(), 1) != s.end(); }
    inline bool picked (const Selection& s, size_t i) { return ! any (s) || (i < s.size() && s[i]); }
    inline int count (const Selection& s) { return (int) std::count (s.begin(), s.end(), 1); }

    // sorts by start (as MidiClip::sort does), carrying the selection along
    inline void sortWith (std::vector<MidiNote>& notes, Selection& sel)
    {
        sel.resize (notes.size(), 0);
        std::vector<size_t> order (notes.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::stable_sort (order.begin(), order.end(), [&] (size_t a, size_t b) { return notes[a].beat < notes[b].beat; });
        std::vector<MidiNote> n; Selection s;
        for (auto i : order) { n.push_back (notes[i]); s.push_back (sel[i]); }
        notes = std::move (n); sel = std::move (s);
    }

    inline void removeSelected (std::vector<MidiNote>& notes, Selection& sel)
    {
        if (! any (sel)) return;
        std::vector<MidiNote> keep;
        for (size_t i = 0; i < notes.size(); ++i) if (! (i < sel.size() && sel[i])) keep.push_back (notes[i]);
        notes = std::move (keep);
        sel.assign (notes.size(), 0);
    }

    // ---- velocity (0..1) ----
    inline float clampVel (float v) { return std::clamp (v, 1.0f / 127.0f, 1.0f); }

    inline void setVelocity (std::vector<MidiNote>& notes, const Selection& sel, float v)
    {
        for (size_t i = 0; i < notes.size(); ++i) if (picked (sel, i)) notes[i].velocity = clampVel (v);
    }

    inline void scaleVelocity (std::vector<MidiNote>& notes, const Selection& sel, float factor)
    {
        for (size_t i = 0; i < notes.size(); ++i) if (picked (sel, i)) notes[i].velocity = clampVel (notes[i].velocity * factor);
    }

    // amount > 0 squeezes toward the average (1 = all the same); amount < 0 spreads away from it
    inline void compressVelocity (std::vector<MidiNote>& notes, const Selection& sel, float amount)
    {
        double sum = 0; int n = 0;
        for (size_t i = 0; i < notes.size(); ++i) if (picked (sel, i)) { sum += notes[i].velocity; ++n; }
        if (n == 0) return;
        const float mean = (float) (sum / n);
        for (size_t i = 0; i < notes.size(); ++i)
            if (picked (sel, i)) notes[i].velocity = clampVel (mean + (notes[i].velocity - mean) * (1.0f - amount));
    }

    // a straight line from `from` at the first picked note to `to` at the last, by time
    inline void rampVelocity (std::vector<MidiNote>& notes, const Selection& sel, float from, float to)
    {
        double b0 = 1e18, b1 = -1e18;
        for (size_t i = 0; i < notes.size(); ++i) if (picked (sel, i)) { b0 = std::min (b0, notes[i].beat); b1 = std::max (b1, notes[i].beat); }
        if (b0 > b1) return;
        for (size_t i = 0; i < notes.size(); ++i)
            if (picked (sel, i))
            {
                const double t = b1 > b0 ? (notes[i].beat - b0) / (b1 - b0) : 1.0;
                notes[i].velocity = clampVel ((float) (from + (to - from) * t));
            }
    }

    // random nudges: velocity by up to +-vel, start by up to +-beats (never before the clip's beat 0)
    inline void humanize (std::vector<MidiNote>& notes, const Selection& sel, float vel, double beats, unsigned seed)
    {
        std::mt19937 rng (seed);
        std::uniform_real_distribution<double> u (-1.0, 1.0);
        for (size_t i = 0; i < notes.size(); ++i)
            if (picked (sel, i))
            {
                notes[i].velocity = clampVel (notes[i].velocity + (float) (u (rng) * vel));
                notes[i].beat = std::max (0.0, notes[i].beat + u (rng) * beats);
            }
    }

    // ---- finders: each returns the notes it found as a selection ----

    // A doubled note: the same pitch starting again within `window` beats of one already sounding there (a double
    // trigger, a pad hit twice, a pasted copy). Of each group the loudest stays unselected; the others are found.
    inline Selection findDoubles (const std::vector<MidiNote>& notes, const Selection& within, double window)
    {
        Selection out (notes.size(), 0);
        std::map<std::pair<int, int>, std::vector<size_t>> byPitch;   // (channel, note) -> notes, in time order
        for (size_t i = 0; i < notes.size(); ++i) if (picked (within, i)) byPitch[{ notes[i].channel, notes[i].note }].push_back (i);
        for (auto& [key, idx] : byPitch)
        {
            std::stable_sort (idx.begin(), idx.end(), [&] (size_t a, size_t b) { return notes[a].beat < notes[b].beat; });
            for (size_t g = 0; g < idx.size();)
            {
                size_t e = g + 1;   // the group: notes starting within window of the group's first
                while (e < idx.size() && notes[idx[e]].beat - notes[idx[g]].beat <= window + 1e-9) ++e;
                if (e - g > 1)
                {
                    size_t keep = idx[g];
                    for (size_t k = g; k < e; ++k) if (notes[idx[k]].velocity > notes[keep].velocity) keep = idx[k];
                    for (size_t k = g; k < e; ++k) if (idx[k] != keep) out[idx[k]] = 1;
                }
                g = e;
            }
        }
        return out;
    }

    // Thinning: where one pitch repeats faster than every `spacing` beats (a dense hi-hat roll, a converted audio
    // part full of retriggers), keep the loudest notes at least `spacing` apart and find the rest.
    inline Selection findThinning (const std::vector<MidiNote>& notes, const Selection& within, double spacing)
    {
        Selection out (notes.size(), 0);
        std::map<std::pair<int, int>, std::vector<size_t>> byPitch;
        for (size_t i = 0; i < notes.size(); ++i) if (picked (within, i)) byPitch[{ notes[i].channel, notes[i].note }].push_back (i);
        for (auto& [key, idx] : byPitch)
        {
            std::stable_sort (idx.begin(), idx.end(), [&] (size_t a, size_t b) { return notes[a].beat < notes[b].beat; });
            for (size_t g = 0; g < idx.size();)
            {
                size_t e = g + 1;   // a cluster: each note closer than spacing to the one before
                while (e < idx.size() && notes[idx[e]].beat - notes[idx[e - 1]].beat < spacing - 1e-9) ++e;
                if (e - g > 1)
                {
                    std::vector<size_t> byVel (idx.begin() + (long) g, idx.begin() + (long) e);
                    std::stable_sort (byVel.begin(), byVel.end(), [&] (size_t a, size_t b) { return notes[a].velocity > notes[b].velocity; });
                    std::vector<double> kept;
                    for (auto i : byVel)
                    {
                        bool clear = true;
                        for (auto b : kept) if (std::abs (notes[i].beat - b) < spacing - 1e-9) { clear = false; break; }
                        if (clear) kept.push_back (notes[i].beat); else out[i] = 1;
                    }
                }
                g = e;
            }
        }
        return out;
    }

    // ghost notes and stray brushes: everything quieter than `below`
    inline Selection findQuiet (const std::vector<MidiNote>& notes, const Selection& within, float below)
    {
        Selection out (notes.size(), 0);
        for (size_t i = 0; i < notes.size(); ++i) if (picked (within, i) && notes[i].velocity < below) out[i] = 1;
        return out;
    }

    // ---- quantize ----

    // plain: every picked start to the nearest grid line (grid in beats, shift = reel beat of the clip's beat 0)
    inline void quantize (std::vector<MidiNote>& notes, const Selection& sel, double grid, double shift, double strength = 1.0)
    {
        if (grid <= 0) return;
        for (size_t i = 0; i < notes.size(); ++i)
            if (picked (sel, i))
            {
                const double reel = notes[i].beat + shift;
                const double target = std::round (reel / grid) * grid - shift;
                notes[i].beat = std::max (0.0, notes[i].beat + (target - notes[i].beat) * strength);
            }
    }

    struct Groove
    {
        double grid = 0.25;    // beats: 1, 1/2, 1/3, 1/4, 1/6, 1/8
        double swing = 0;      // the off-beats' delay, as a share of the grid (0 = straight, 1/3 = triplet feel)
        double spread = 0;     // how far the notes sit from that groove on average, in beats, before moving
        int notes = 0;
        bool triplet() const { return std::abs (grid - 1.0 / 3) < 1e-6 || std::abs (grid - 1.0 / 6) < 1e-6; }
        juce::String name() const
        {
            const double q = 1.0 / grid * 4;   // 4 = quarter
            if (triplet()) return "1/" + juce::String ((int) std::llround (q * 2 / 3)) + " triplets";
            return "1/" + juce::String ((int) std::llround (q));
        }
    };

    // chords and flams: picked notes whose starts lie within `tight` beats of the group's first note
    inline std::vector<std::vector<size_t>> groups (const std::vector<MidiNote>& notes, const Selection& sel, double tight)
    {
        std::vector<size_t> idx;
        for (size_t i = 0; i < notes.size(); ++i) if (picked (sel, i)) idx.push_back (i);
        std::stable_sort (idx.begin(), idx.end(), [&] (size_t a, size_t b) { return notes[a].beat < notes[b].beat; });
        std::vector<std::vector<size_t>> out;
        for (auto i : idx)
        {
            if (! out.empty() && notes[i].beat - notes[out.back().front()].beat <= tight) out.back().push_back (i);
            else out.push_back ({ i });
        }
        return out;
    }

    // where a groove puts the line nearest to reel beat b
    inline double grooveTarget (double b, double grid, double swing)
    {
        // pairs of grid steps: the first on the line, the second late by swing * grid
        const double pair = grid * 2;
        const double base = std::floor (b / pair) * pair;
        const double cands[] = { base, base + grid * (1 + swing), base + pair };
        double best = cands[0];
        for (auto c : cands) if (std::abs (c - b) < std::abs (best - b)) best = c;
        return best;
    }

    // finds the groove of the picked notes (their reel beats are note.beat + shift)
    inline Groove detect (const std::vector<MidiNote>& notes, const Selection& sel, double shift)
    {
        Groove g;
        std::vector<double> starts;
        for (auto& grp : groups (notes, sel, 1.0 / 48)) starts.push_back (notes[grp.front()].beat + shift);
        g.notes = (int) starts.size();
        if (starts.size() < 2) return g;

        auto rmsOn = [&] (double grid, double swing)
        {
            double e = 0;
            for (auto b : starts) { const double d = b - grooveTarget (b, grid, swing); e += d * d; }
            return std::sqrt (e / (double) starts.size());
        };

        // the coarsest grid the notes fit: an error under a sixth of the step, or 10 ms at 120 bpm, whichever is more
        // (a sloppy part on a fine grid still reads as that grid, a tight one is not mistaken for a coarser one)
        const double grids[] = { 1.0, 0.5, 1.0 / 3, 0.25, 1.0 / 6, 0.125 };
        g.grid = 0.125;
        for (auto grid : grids)
        {
            if (rmsOn (grid, 0) <= std::max (grid / 6.0, 0.02)) { g.grid = grid; break; }
        }

        // swing: for straight grids, try delaying every second line; keep it if it fits clearly better
        const bool straight = std::abs (g.grid - 1.0 / 3) > 1e-6 && std::abs (g.grid - 1.0 / 6) > 1e-6;
        if (straight && g.grid < 1.0)
        {
            // a coarser straight grid with swing can explain notes that looked finer (8ths swung read as 1/8 triplets)
            for (auto grid : { 1.0, 0.5, 0.25 })
            {
                if (grid < g.grid - 1e-9) break;
                double bestS = 0, bestE = rmsOn (grid, 0);
                for (double s = 0.04; s <= 0.67; s += 0.01)
                    if (const double e = rmsOn (grid, s); e < bestE - 1e-9) { bestE = e; bestS = s; }
                if (bestS > 0.05 && bestE <= std::max (grid / 6.0, 0.02) && bestE < rmsOn (grid, 0) * 0.7) { g.grid = grid; g.swing = bestS; break; }
            }
        }
        g.spread = rmsOn (g.grid, g.swing);
        return g;
    }

    // moves the picked notes `strength` of the way onto the groove; chords and flams move as one so their spread stays
    inline Groove smartQuantize (std::vector<MidiNote>& notes, const Selection& sel, double shift, double strength, bool keepSwing = true)
    {
        auto g = detect (notes, sel, shift);
        if (! keepSwing) g.swing = 0;
        for (auto& grp : groups (notes, sel, 1.0 / 48))
        {
            const double b = notes[grp.front()].beat + shift;
            const double d = (grooveTarget (b, g.grid, g.swing) - b) * strength;
            for (auto i : grp) notes[i].beat = std::max (0.0, notes[i].beat + d);
        }
        return g;
    }

    // ---- controller lanes (volume CC 7, expression 11, mod wheel 1, sustain 64) ----
    inline bool isCC (const MidiEvent& e, int cc) { return e.size == 3 && (e.bytes[0] & 0xf0) == 0xb0 && e.bytes[1] == cc; }

    inline MidiEvent ccEvent (double beat, int cc, int value, int channel = 1)
    {
        MidiEvent e;
        e.beat = beat; e.size = 3;
        e.bytes = { (juce::uint8) (0xb0 | ((channel - 1) & 15)), (juce::uint8) cc, (juce::uint8) std::clamp (value, 0, 127) };
        return e;
    }

    // replaces the controller's events between b0 and b1 with `points` (beat, value), in order
    inline void writeCC (std::vector<MidiEvent>& events, int cc, double b0, double b1, const std::vector<std::pair<double, int>>& points)
    {
        std::vector<MidiEvent> keep;
        for (auto& e : events) if (! (isCC (e, cc) && e.beat >= b0 - 1e-9 && e.beat <= b1 + 1e-9)) keep.push_back (e);
        for (auto& [b, v] : points) keep.push_back (ccEvent (b, cc, v));
        std::stable_sort (keep.begin(), keep.end(), [] (const MidiEvent& a, const MidiEvent& b) { return a.beat < b.beat; });
        events = std::move (keep);
    }

    inline void clearCC (std::vector<MidiEvent>& events, int cc)
    {
        events.erase (std::remove_if (events.begin(), events.end(), [cc] (const MidiEvent& e) { return isCC (e, cc); }), events.end());
    }
}
