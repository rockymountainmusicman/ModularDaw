#pragma once

// The mixdown machine: the whole mix printed to a two-track (or any machine on the list) after the master fader and
// before the safety limiter, the second tape stage of the old studios (24-track for the tracks, then mixdown to a
// half-inch or quarter-inch two-track). Off by default: the mix goes straight out. Bounces go through it, so a print
// sounds as it does here. The sound is the reel's tape models (TapeMachine.h), played on both sides in step.
#include "../engine/Graph.h"
#include "TapeMachine.h"

namespace mdaw
{
    struct MixdownTape final : Processor
    {
        std::atomic<int> machine { 0 };        // tape::models() index; 0 = no mixdown tape
        std::atomic<float> driveDb { 0.0f };   // how hard the mix is printed, -6 .. +6

        template <typename V> void visit (V&& v) { v ("machine", machine); v ("drive", driveDb); }
        void setDefaults() { machine = 0; driveDb = 0.0f; }

        // the machines a mix is usually printed to: the two-tracks first
        static constexpr int kSuggested[] = { 2, 5, 3 };   // Meridian Half, Airwave Two, Coastline Quarter

        int latencySamples() const override { return on() ? tape::Colour::latency (sr) : 0; }
        void prepare (double sampleRate, int) override { sr = sampleRate > 0 ? sampleRate : 48000.0; left = {}; right = {}; }

        void process (const StereoBuf* in, StereoBuf* out, int n) override
        {
            for (int i = 0; i < n; ++i) { out[0].l[i] = in[0].l[i]; out[0].r[i] = in[0].r[i]; }
            const int m = machine.load();
            if (m <= 0 || m >= (int) tape::models().size()) return;
            const float d = std::clamp (driveDb.load(), -6.0f, 6.0f);
            left.process (out[0].l, nullptr, n, m, d, sr);
            right.process (out[0].r, nullptr, n, m, d, sr);
        }

    private:
        bool on() const { const int m = machine.load(); return m > 0 && m < (int) tape::models().size(); }
        double sr = 48000.0;
        tape::Colour left, right;
    };
}
