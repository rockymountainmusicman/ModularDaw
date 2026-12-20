#pragma once

// Modular DAW by uFx Audio: the processing graph (JUCE-free so it can be tested on its own).
//
// Every module is a Processor with stereo input and output PORTS. Cables join an output port to an input port. The graph
// is edited on the message thread, compiled into a Plan (run order, buffers, delay lines) and handed to the audio thread
// without locks (Engine.h).
//
// Rules carried over from The Workshop's lanes (LaneMix.h):
//   - several cables into one input are summed, and lined up in time first;
//   - every input of a node is lined up with its most latent input, so everything that reaches the device output is in
//     time, and the latency the host sees does not change when something is bypassed (a bypassed node still delays by
//     its latency);
//   - a cable that would close a loop is refused. A deliberate loop goes through a Feedback pair (Feedback.h), which
//     adds one block of delay.
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace mdaw
{
    constexpr int kMaxBlock = 1024;   // larger device blocks are processed in pieces

    struct StereoBuf { float* l = nullptr; float* r = nullptr; };

    class Processor
    {
    public:
        virtual ~Processor() = default;
        virtual int numInputs() const  { return 1; }
        virtual int numOutputs() const { return 1; }
        virtual int latencySamples() const { return 0; }
        virtual void prepare (double sampleRate, int maxBlock) { (void) sampleRate; (void) maxBlock; }
        // in: numInputs() ports, read only (they can be another node's output). out: numOutputs() ports to fill.
        virtual void process (const StereoBuf* in, StereoBuf* out, int n) = 0;

        std::atomic<bool> bypassed { false };   // port 0 passes to port 0, delayed by the latency; other outputs silent
    };

    struct PortRef
    {
        int node = -1, port = 0;
        bool operator== (const PortRef& o) const { return node == o.node && port == o.port; }
        bool operator!= (const PortRef& o) const { return ! (*this == o); }
    };

    struct Cable
    {
        PortRef from, to;
        float gain = 1.0f;
        bool operator== (const Cable& o) const { return from == o.from && to == o.to; }
    };

    // The graph as edited on the message thread.
    //   wires  cables inside and between modules that are not on the patchbay (a channel's internal path)
    //   patch  cables the patchbay resolved (Patchbay.h replaces the whole set at once)
    class Graph
    {
    public:
        struct Node { std::shared_ptr<Processor> proc; std::string name; };

        int add (std::shared_ptr<Processor> p, std::string name)
        {
            nodes.push_back ({ std::move (p), std::move (name) });
            ++version;
            return (int) nodes.size() - 1;
        }

        // the node's slot stays (ids never move); its cables go
        void remove (int id)
        {
            if (! alive (id)) return;
            nodes[(size_t) id].proc.reset();
            auto touches = [id] (const Cable& c) { return c.from.node == id || c.to.node == id; };
            wires.erase (std::remove_if (wires.begin(), wires.end(), touches), wires.end());
            patch.erase (std::remove_if (patch.begin(), patch.end(), touches), patch.end());
            ++version;
        }

        bool alive (int id) const { return id >= 0 && id < (int) nodes.size() && nodes[(size_t) id].proc != nullptr; }
        Processor* get (int id) const { return alive (id) ? nodes[(size_t) id].proc.get() : nullptr; }
        int size() const { return (int) nodes.size(); }
        const Node& node (int id) const { return nodes[(size_t) id]; }

        bool validCable (const Cable& c) const
        {
            return alive (c.from.node) && alive (c.to.node)
                && c.from.port >= 0 && c.from.port < get (c.from.node)->numOutputs()
                && c.to.port >= 0 && c.to.port < get (c.to.node)->numInputs();
        }

        // false (and nothing changes) if the cable is invalid, already there, or would close a loop
        bool connect (Cable c)
        {
            if (! validCable (c)) return false;
            if (std::find (wires.begin(), wires.end(), c) != wires.end()) return false;
            auto trial = wires; trial.push_back (c);
            if (hasLoop (trial, patch)) return false;
            wires = std::move (trial);
            ++version;
            return true;
        }

        bool disconnect (PortRef from, PortRef to)
        {
            auto it = std::find (wires.begin(), wires.end(), Cable { from, to });
            if (it == wires.end()) return false;
            wires.erase (it);
            ++version;
            return true;
        }

        // replaces every patchbay cable; false (nothing changes) if one is invalid or the set closes a loop
        bool setPatchCables (std::vector<Cable> cables)
        {
            for (auto& c : cables) if (! validCable (c)) return false;
            if (hasLoop (wires, cables)) return false;
            patch = std::move (cables);
            ++version;
            return true;
        }

        bool wouldLoop (const std::vector<Cable>& patchCables) const { return hasLoop (wires, patchCables); }

        std::vector<Cable> allCables() const
        {
            auto all = wires;
            all.insert (all.end(), patch.begin(), patch.end());
            return all;
        }

        const std::vector<Cable>& wireCables() const  { return wires; }
        const std::vector<Cable>& patchCables() const { return patch; }

        // run order (Kahn); empty if there is a loop
        std::vector<int> order() const { std::vector<int> o; topo (allCables(), o); return o; }

        uint64_t version = 0;

    private:
        std::vector<Node> nodes;
        std::vector<Cable> wires, patch;

        bool topo (const std::vector<Cable>& cables, std::vector<int>& out) const
        {
            out.clear();
            const int n = size();
            std::vector<int> indeg ((size_t) n, 0);
            std::vector<std::vector<int>> next ((size_t) n);
            for (auto& c : cables)
            {
                if (c.from.node < 0 || c.from.node >= n || c.to.node < 0 || c.to.node >= n) continue;
                next[(size_t) c.from.node].push_back (c.to.node);
                ++indeg[(size_t) c.to.node];
            }
            std::vector<int> ready;
            for (int i = 0; i < n; ++i) if (alive (i) && indeg[(size_t) i] == 0) ready.push_back (i);
            // lowest id first, so the order is stable from one compile to the next
            while (! ready.empty())
            {
                std::sort (ready.begin(), ready.end(), std::greater<int>());
                const int v = ready.back(); ready.pop_back();
                out.push_back (v);
                for (int w : next[(size_t) v]) if (--indeg[(size_t) w] == 0) ready.push_back (w);
            }
            int aliveCount = 0;
            for (int i = 0; i < n; ++i) if (alive (i)) ++aliveCount;
            if ((int) out.size() != aliveCount) { out.clear(); return false; }
            return true;
        }

        bool hasLoop (const std::vector<Cable>& a, const std::vector<Cable>& b) const
        {
            auto all = a; all.insert (all.end(), b.begin(), b.end());
            for (auto& c : all) if (c.from.node == c.to.node) return true;
            std::vector<int> o;
            return ! topo (all, o);
        }
    };
}
