#pragma once
#include <functional>

// Modular DAW by uFx Audio: phase 1 stand-in modules (JUCE-free). A plain channel (trim, fader, pan, mute) and the mix
// bus, so the engine and patchbay can be played through before the theme modules exist. Controls are atomics, set from
// the UI and read once per block, with the gain ramped across the block so moves do not click.
#include "Graph.h"

#include <cmath>
#include <array>
#include <algorithm>

namespace mdaw
{
    inline float dbToGain (float db) { return db <= -90.0f ? 0.0f : std::pow (10.0f, db / 20.0f); }

    class PlainChannel final : public Processor
    {
    public:
        std::atomic<float> trimDb { 0.0f }, faderDb { 0.0f }, pan { 0.0f };   // pan -1 .. 1, constant power
        std::atomic<bool> mute { false };
        std::atomic<float> meter { 0.0f };                                     // peak of the last block, after the fader

        // Solo: while any channel sharing soloCount is soloed, the others fall silent (their sends too), unless the
        // console marks them as implied: a track that feeds a soloed aux bus, or a bus that a soloed track feeds, keeps
        // playing (Console::recountSolos works that out). onSolo lets the console recount at once.
        std::atomic<bool> solo { false }, implied { false };
        std::atomic<int>* soloCount = nullptr;
        std::function<void()> onSolo;
        void setSolo (bool on)
        {
            if (solo.exchange (on) == on) return;
            if (onSolo) onSolo();
            else if (soloCount != nullptr) soloCount->fetch_add (on ? 1 : -1);
        }
        bool silenced() const
        {
            return mute.load() || (soloCount != nullptr && soloCount->load() > 0 && ! solo.load() && ! implied.load());
        }

        void process (const StereoBuf* in, StereoBuf* out, int n) override
        {
            const float g = silenced() ? 0.0f : dbToGain (trimDb.load() + faderDb.load());
            const float p = std::clamp (pan.load(), -1.0f, 1.0f), a = (p + 1.0f) * 0.25f * 3.14159265f;
            const float tl = g * std::cos (a) * 1.41421356f, tr = g * std::sin (a) * 1.41421356f;   // centre = unity on both sides
            float pk = 0.0f;
            for (int i = 0; i < n; ++i)
            {
                const float k = (float) (i + 1) / (float) n;
                const float gl = gainL + (tl - gainL) * k, gr = gainR + (tr - gainR) * k;
                out[0].l[i] = gl * in[0].l[i]; out[0].r[i] = gr * in[0].r[i];
                pk = std::max (pk, std::max (std::abs (out[0].l[i]), std::abs (out[0].r[i])));
            }
            gainL = tl; gainR = tr;
            meter.store (pk);
        }

    private:
        float gainL = 1.0f, gainR = 1.0f;
    };

    class MasterFader final : public Processor
    {
    public:
        std::atomic<float> faderDb { 0.0f };
        std::atomic<float> meterL { 0.0f }, meterR { 0.0f };   // peak of the last block, after the fader
        // for the main-out LED meters: the loudest peak since the meter last read it (it takes it with exchange), so a
        // short transient between two repaints is never missed
        std::atomic<float> holdL { 0.0f }, holdR { 0.0f };

        void process (const StereoBuf* in, StereoBuf* out, int n) override
        {
            const float t = dbToGain (faderDb.load());
            float pl = 0.0f, pr = 0.0f;
            for (int i = 0; i < n; ++i)
            {
                const float gg = gain + (t - gain) * (float) (i + 1) / (float) n;
                out[0].l[i] = gg * in[0].l[i]; out[0].r[i] = gg * in[0].r[i];
                pl = std::max (pl, std::abs (out[0].l[i])); pr = std::max (pr, std::abs (out[0].r[i]));
            }
            gain = t;
            meterL.store (pl); meterR.store (pr);
            raise (holdL, pl); raise (holdR, pr);
        }

    private:
        float gain = 1.0f;
        static void raise (std::atomic<float>& a, float v)
        {
            float cur = a.load();
            while (v > cur && ! a.compare_exchange_weak (cur, v)) {}
        }
    };

    // A channel's aux sends. Input 0 is the signal before the fader, input 1 after it; each send picks one, applies its
    // level (ramped), and feeds its own output, which the console wires to an aux bus.
    class SendNode final : public Processor
    {
    public:
        static constexpr int kSends = 4;
        std::array<std::atomic<float>, kSends> levelDb;     // -90 (off) .. +6
        std::array<std::atomic<bool>, kSends> pre;          // true = before the fader
        std::atomic<bool>* mute = nullptr;                  // the channel's mute cuts every send
        const PlainChannel* channel = nullptr;              // when set, its mute and solo (silenced) cut every send

        SendNode()
        {
            for (auto& l : levelDb) l = -90.0f;
            for (auto& p : pre) p = false;
        }

        int numInputs() const override { return 2; }
        int numOutputs() const override { return kSends; }

        void process (const StereoBuf* in, StereoBuf* out, int n) override
        {
            const bool muted = channel != nullptr ? channel->silenced() : (mute != nullptr && mute->load());
            for (int k = 0; k < kSends; ++k)
            {
                const float t = muted ? 0.0f : dbToGain (levelDb[(size_t) k].load());
                const StereoBuf& src = in[pre[(size_t) k].load() ? 0 : 1];
                float& g = gain[(size_t) k];
                if (t <= 0.0f && g <= 0.0f)
                {
                    std::fill (out[k].l, out[k].l + n, 0.0f); std::fill (out[k].r, out[k].r + n, 0.0f);
                    continue;
                }
                for (int i = 0; i < n; ++i)
                {
                    const float gg = g + (t - g) * (float) (i + 1) / (float) n;
                    out[k].l[i] = src.l[i] * gg; out[k].r[i] = src.r[i] * gg;
                }
                g = t;
            }
        }

    private:
        std::array<float, kSends> gain {};
    };

    // a summing point: the graph sums every cable into its input, this passes the sum on
    class SumNode final : public Processor
    {
    public:
        void process (const StereoBuf* in, StereoBuf* out, int n) override
        {
            for (int i = 0; i < n; ++i) { out[0].l[i] = in[0].l[i]; out[0].r[i] = in[0].r[i]; }
        }
    };
}
