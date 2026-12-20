#pragma once
// Small processors for the tests and the bench.
#include "engine/Engine.h"
#include <cstdio>

namespace mdawtest
{
    using namespace mdaw;

    struct Gain final : Processor
    {
        float l, r;
        explicit Gain (float g) : l (g), r (g) {}
        Gain (float gl, float gr) : l (gl), r (gr) {}
        void process (const StereoBuf* in, StereoBuf* out, int n) override
        {
            for (int i = 0; i < n; ++i) { out[0].l[i] = l * in[0].l[i]; out[0].r[i] = r * in[0].r[i]; }
        }
    };

    // a plugin with latency: delays by d samples and says so
    struct Latent final : Processor
    {
        DelayLine dl; int d;
        explicit Latent (int samples) : d (samples) { dl.init (d); }
        int latencySamples() const override { return d; }
        void process (const StereoBuf* in, StereoBuf* out, int n) override
        {
            std::memcpy (out[0].l, in[0].l, sizeof (float) * (size_t) n);
            std::memcpy (out[0].r, in[0].r, sizeof (float) * (size_t) n);
            dl.process (out[0].l, out[0].r, n);
        }
    };

    // counts how many are alive, to check that removed nodes are freed (on the message thread)
    struct Counted final : Processor
    {
        static inline int alive = 0;
        Counted() { ++alive; }
        ~Counted() override { --alive; }
        void process (const StereoBuf* in, StereoBuf* out, int n) override
        {
            std::memcpy (out[0].l, in[0].l, sizeof (float) * (size_t) n);
            std::memcpy (out[0].r, in[0].r, sizeof (float) * (size_t) n);
        }
    };

    // runs a mono input signal through the engine; returns the stereo output of pair 0
    struct Runner
    {
        Engine& e;
        int block;
        explicit Runner (Engine& en, int blk = 64) : e (en), block (blk) {}

        void run (const std::vector<std::vector<float>>& ins, std::vector<float>& L, std::vector<float>& R, int outPairs = 1)
        {
            const size_t len = ins.empty() ? L.size() : ins[0].size();
            L.assign (len, 0.0f); R.assign (len, 0.0f);
            std::vector<std::vector<float>> outs ((size_t) (2 * outPairs), std::vector<float> (len, 0.0f));
            for (size_t s = 0; s < len; s += (size_t) block)
            {
                const int n = (int) std::min ((size_t) block, len - s);
                std::vector<const float*> ip; for (auto& v : ins) ip.push_back (v.data() + s);
                std::vector<float*> op; for (auto& v : outs) op.push_back (v.data() + s);
                e.process (ip.data(), (int) ip.size(), op.data(), (int) op.size(), n);
            }
            L = outs[0]; R = outs[1];
        }
    };
}
