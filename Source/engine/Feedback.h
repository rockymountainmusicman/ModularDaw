#pragma once

// Modular DAW by uFx Audio: a deliberate loop (a tape echo through a send, a feedback patch).
// The graph refuses loops, so a loop goes through a Feedback pair: the Send node takes the signal in, the Return node plays
// it one block later. Return has no input in the graph, so the graph stays loop-free.
#include "Graph.h"

#include <cstring>

namespace mdaw
{
    struct FeedbackState
    {
        std::vector<float> l = std::vector<float> ((size_t) kMaxBlock, 0.0f), r = std::vector<float> ((size_t) kMaxBlock, 0.0f);
        int n = 0;
    };

    class FeedbackSend final : public Processor
    {
    public:
        explicit FeedbackSend (std::shared_ptr<FeedbackState> s) : st (std::move (s)) {}
        int numOutputs() const override { return 0; }
        void process (const StereoBuf* in, StereoBuf*, int n) override
        {
            std::memcpy (st->l.data(), in[0].l, sizeof (float) * (size_t) n);
            std::memcpy (st->r.data(), in[0].r, sizeof (float) * (size_t) n);
            st->n = n;
        }
    private:
        std::shared_ptr<FeedbackState> st;
    };

    class FeedbackReturn final : public Processor
    {
    public:
        explicit FeedbackReturn (std::shared_ptr<FeedbackState> s) : st (std::move (s)) {}
        int numInputs() const override { return 0; }
        void process (const StereoBuf*, StereoBuf* out, int n) override
        {
            const int k = std::min (n, st->n);
            std::memcpy (out[0].l, st->l.data(), sizeof (float) * (size_t) k);
            std::memcpy (out[0].r, st->r.data(), sizeof (float) * (size_t) k);
            std::memset (out[0].l + k, 0, sizeof (float) * (size_t) (n - k));
            std::memset (out[0].r + k, 0, sizeof (float) * (size_t) (n - k));
        }
    private:
        std::shared_ptr<FeedbackState> st;
    };

    struct FeedbackPair { int send = -1, ret = -1; };

    template <typename EngineT>
    FeedbackPair addFeedback (EngineT& engine, const std::string& name)
    {
        auto st = std::make_shared<FeedbackState>();
        return { engine.add (std::make_shared<FeedbackSend> (st), name + " send"), engine.add (std::make_shared<FeedbackReturn> (st), name + " return") };
    }
}
