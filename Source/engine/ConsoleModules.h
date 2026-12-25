#pragma once
#include <cstring>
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
        // SENDS ONLY: the channel is cut from the mix (and its direct-out jack) but still feeds its aux sends, pre
        // and post fader. Port 0 is the channel's output (to the mix), port 1 the same signal for the sends, always.
        std::atomic<bool> sendsOnly { false };
        int numOutputs() const override { return 2; }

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

        // The pan law, shared by the console: how loud a mono source is in the middle against the sides.
        //   0  0 dB centre (constant power, made up so a centred source is at unity; the sides +3 dB)
        //   1  -3 dB centre (constant power)     2  -4.5 dB centre     3  -6 dB centre (linear)
        // A stereo source (its two sides differ) is truly panned: the whole image moves, with each side placed by the
        // same law, so panning it does not change its loudness and in the middle it is exactly as it came in.
        std::atomic<int>* panLaw = nullptr;
        static constexpr int kPanLaws = 4;
        static const char* panLawName (int law)
        {
            switch (law) { case 1: return "-3 dB (constant power)"; case 2: return "-4.5 dB"; case 3: return "-6 dB (linear)"; default: return "0 dB centre (compensated)"; }
        }
        // the gains of a mono source at x (0 = hard left, 1 = hard right)
        static void lawGains (int law, float x, float& gl, float& gr)
        {
            const float a = x * 1.5707963f, cl = std::cos (a), cr = std::sin (a);
            switch (law)
            {
                case 1: gl = cl; gr = cr; break;
                case 2: gl = std::sqrt (cl * (1.0f - x)); gr = std::sqrt (cr * x); break;
                case 3: gl = 1.0f - x; gr = x; break;
                default: gl = cl * 1.41421356f; gr = cr * 1.41421356f; break;
            }
        }

        void process (const StereoBuf* in, StereoBuf* out, int n) override
        {
            const float g = silenced() ? 0.0f : dbToGain (trimDb.load() + faderDb.load());
            const float p = std::clamp (pan.load(), -1.0f, 1.0f);
            const int law = panLaw != nullptr ? std::clamp (panLaw->load(), 0, kPanLaws - 1) : 0;
            const bool stereo = std::memcmp (in[0].l, in[0].r, sizeof (float) * (size_t) n) != 0;
            // the target mix: out L = ll * in L + rl * in R, out R = lr * in L + rr * in R
            float ll, lr, rl, rr;
            if (! stereo)
            {
                float gl, gr; lawGains (law, (p + 1.0f) * 0.5f, gl, gr);
                ll = gl; rr = gr; lr = rl = 0.0f;
            }
            else
            {
                float el, er; lawGains (law, 0.0f, el, er);   // a side's own gain at its own edge: unity after this
                const float xL = p > 0.0f ? p : 0.0f, xR = p < 0.0f ? 1.0f + p : 1.0f;
                float a, b, c, d;
                lawGains (law, xL, a, b);   // where the left side goes
                lawGains (law, xR, c, d);   // where the right side goes
                ll = a / el; lr = b / el; rl = c / el; rr = d / el;
            }
            ll *= g; lr *= g; rl *= g; rr *= g;
            float pk = 0.0f;
            for (int i = 0; i < n; ++i)
            {
                const float k = (float) (i + 1) / (float) n;
                const float cll = mLL + (ll - mLL) * k, clr = mLR + (lr - mLR) * k, crl = mRL + (rl - mRL) * k, crr = mRR + (rr - mRR) * k;
                const float xl = in[0].l[i], xr = in[0].r[i];
                out[1].l[i] = cll * xl + crl * xr;
                out[1].r[i] = clr * xl + crr * xr;
                pk = std::max (pk, std::max (std::abs (out[1].l[i]), std::abs (out[1].r[i])));
            }
            mLL = ll; mLR = lr; mRL = rl; mRR = rr;
            meter.store (pk);
            // to the mix: faded in and out over the block so the switch doesn't click
            const float want = sendsOnly.load() ? 0.0f : 1.0f;
            for (int i = 0; i < n; ++i)
            {
                const float k = mixGain + (want - mixGain) * (float) (i + 1) / (float) n;
                out[0].l[i] = out[1].l[i] * k; out[0].r[i] = out[1].r[i] * k;
            }
            mixGain = want;
        }

    private:
        float mLL = 1.0f, mLR = 0.0f, mRL = 0.0f, mRR = 1.0f, mixGain = 1.0f;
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
        static constexpr int kSends = 8;       // send k feeds aux bus k (Umberto, December 23: eight sends per channel)
        static constexpr int kKnobs = 4;       // the strip has knobs for the first four; all eight are in its SENDS panel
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
