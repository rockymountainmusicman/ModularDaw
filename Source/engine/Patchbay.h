#pragma once

// Modular DAW by uFx Audio: the virtual patchbay (JUCE-free).
//
// A bay is rows of jack PAIRS. The top jack carries a source (a module output), the bottom jack feeds a destination (a
// module input). Each pair has a normal mode, as on a hardware bay:
//   normalled    top feeds bottom until either jack is patched (channel out to tape in)
//   half-normal  patching the top jack takes a copy and keeps the normal; patching the bottom jack breaks it
//                (insert sends: mult a signal off without losing it)
//   open         nothing flows until patched (spare inputs, outboard)
// MULTS are rows of linked jacks: everything patched into a mult is summed and comes out of every jack of it.
//
// Cords go from a top jack or a mult to a bottom jack or a mult. apply() turns the normals and cords into the graph's patch
// cables; a cord that would close a loop is refused when you patch it.
#include "Graph.h"

#include <cstring>

namespace mdaw
{
    enum class Normal { open, normalled, halfNormal };

    struct JackPair
    {
        std::string label;
        PortRef source;   // top jack (node -1 = nothing behind it)
        PortRef dest;     // bottom jack (node -1 = nothing behind it)
        Normal normal = Normal::normalled;
        bool removed = false;   // a removed pair keeps its number (cords and numbers never shift) but does nothing
    };

    struct Jack
    {
        enum Kind { top, bottom, mult } kind = top;
        int index = 0;   // pair or mult number
        bool operator== (const Jack& o) const { return kind == o.kind && index == o.index; }
    };

    struct Cord
    {
        Jack from, to;
        float gain = 1.0f;
        bool operator== (const Cord& o) const { return from == o.from && to == o.to; }
    };

    // a mult's node: sums what comes in, gives it to everything that goes out
    class MultNode final : public Processor
    {
    public:
        void process (const StereoBuf* in, StereoBuf* out, int n) override
        {
            std::memcpy (out[0].l, in[0].l, sizeof (float) * (size_t) n);
            std::memcpy (out[0].r, in[0].r, sizeof (float) * (size_t) n);
        }
    };

    class Patchbay
    {
    public:
        explicit Patchbay (Graph& graph) : g (graph) {}

        int addPair (JackPair p) { pairs.push_back (std::move (p)); return (int) pairs.size() - 1; }

        // adds a mult (its node goes into the graph) and returns its number
        int addMult (std::shared_ptr<MultNode> node)
        {
            mults.push_back (g.add (std::move (node), "Mult " + std::to_string (mults.size() + 1)));
            return (int) mults.size() - 1;
        }

        int numPairs() const { return (int) pairs.size(); }

        // pulls the pair's cords and takes it out of the bay (its module is going away)
        void removePair (int i)
        {
            if (i < 0 || i >= numPairs()) return;
            auto touches = [i] (const Cord& c) { return (c.from.kind == Jack::top && c.from.index == i) || (c.to.kind == Jack::bottom && c.to.index == i); };
            patched.erase (std::remove_if (patched.begin(), patched.end(), touches), patched.end());
            pairs[(size_t) i] = { "", { -1, 0 }, { -1, 0 }, Normal::open, true };
            apply();
        }

        // cords that lead to a node that is gone are dropped (call after removing a node from the graph)
        void dropDeadCords()
        {
            for (auto& p : pairs)
            {
                if (p.source.node >= 0 && ! g.alive (p.source.node)) p.source = { -1, 0 };
                if (p.dest.node >= 0 && ! g.alive (p.dest.node)) p.dest = { -1, 0 };
            }
            apply();
        }
        JackPair& pair (int i) { return pairs[(size_t) i]; }
        const std::vector<Cord>& cords() const { return patched; }

        // false (nothing changes) if the cord is the wrong way round, already there, or would close a loop
        bool patch (Cord c)
        {
            if (! validEnds (c) || std::find (patched.begin(), patched.end(), c) != patched.end()) return false;
            patched.push_back (c);
            if (! apply()) { patched.pop_back(); apply(); return false; }
            return true;
        }

        bool unpatch (Jack from, Jack to)
        {
            auto it = std::find (patched.begin(), patched.end(), Cord { from, to });
            if (it == patched.end()) return false;
            patched.erase (it);
            apply();
            return true;
        }

        // pulls every cord out of a jack
        void clearJack (Jack j)
        {
            patched.erase (std::remove_if (patched.begin(), patched.end(), [&] (const Cord& c) { return c.from == j || c.to == j; }),
                           patched.end());
            apply();
        }

        // an insert in one step: the point's top jack (its send) into the unit's bottom jack (its input), and the unit's
        // top jack (its output) back into the point's bottom jack (its return). The unit's own cords and the point's
        // return cords come out first, so the unit sits in one place. False (nothing new patched) if it would loop.
        bool loopThrough (int point, int unit)
        {
            if (point == unit || point < 0 || unit < 0 || point >= numPairs() || unit >= numPairs()) return false;
            clearJack ({ Jack::top, unit });
            clearJack ({ Jack::bottom, unit });
            clearJack ({ Jack::bottom, point });
            const Cord send { { Jack::top, point }, { Jack::bottom, unit } };
            const Cord ret { { Jack::top, unit }, { Jack::bottom, point } };
            if (! patch (send)) return false;
            if (! patch (ret)) { unpatch (send.from, send.to); return false; }
            return true;
        }

        void setNormal (int pairIndex, Normal n) { pairs[(size_t) pairIndex].normal = n; apply(); }

        // is the pair's normal passing signal right now?
        bool normalActive (int i) const
        {
            const auto& p = pairs[(size_t) i];
            const bool topUsed = std::any_of (patched.begin(), patched.end(), [i] (const Cord& c) { return c.from == Jack { Jack::top, i }; });
            const bool bottomUsed = std::any_of (patched.begin(), patched.end(), [i] (const Cord& c) { return c.to == Jack { Jack::bottom, i }; });
            switch (p.normal)
            {
                case Normal::normalled:  return ! topUsed && ! bottomUsed;
                case Normal::halfNormal: return ! bottomUsed;
                case Normal::open:       return false;
            }
            return false;
        }

        // the graph's patch cables for the bay as it stands
        std::vector<Cable> resolve() const
        {
            std::vector<Cable> out;
            for (int i = 0; i < numPairs(); ++i)
            {
                const auto& p = pairs[(size_t) i];
                if (p.source.node >= 0 && p.dest.node >= 0 && normalActive (i)) out.push_back ({ p.source, p.dest, 1.0f });
            }
            for (auto& c : patched)
            {
                const PortRef src = c.from.kind == Jack::mult ? PortRef { mults[(size_t) c.from.index], 0 } : pairs[(size_t) c.from.index].source;
                const PortRef dst = c.to.kind == Jack::mult ? PortRef { mults[(size_t) c.to.index], 0 } : pairs[(size_t) c.to.index].dest;
                if (src.node >= 0 && dst.node >= 0) out.push_back ({ src, dst, c.gain });
            }
            return out;
        }

        // pushes the bay into the graph; false if it would close a loop (the graph keeps its last good set)
        bool apply() { return g.setPatchCables (resolve()); }

    private:
        Graph& g;
        std::vector<JackPair> pairs;
        std::vector<int> mults;   // node ids
        std::vector<Cord> patched;

        bool validEnds (const Cord& c) const
        {
            auto ok = [this] (const Jack& j) { return j.kind == Jack::mult ? j.index >= 0 && j.index < (int) mults.size()
                                                                            : j.index >= 0 && j.index < (int) pairs.size(); };
            auto live = [this] (const Jack& j) { return j.kind == Jack::mult || ! pairs[(size_t) j.index].removed; };
            return ok (c.from) && ok (c.to) && live (c.from) && live (c.to) && c.from.kind != Jack::bottom && c.to.kind != Jack::top;
        }
    };
}
