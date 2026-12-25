#pragma once

// Console automation (Umberto, December 23). With AUTO on, every control moved while the song plays is recorded as it
// moves, and played back on the next pass: faders, CUT and SOLO, pans, sends, the EQ and filters, the dynamics, or
// everything, as chosen in its setup. Two ways to ride a control:
//   Touch: while the mouse holds it, it records; let go and it glides back to the moves already there.
//   Latch: once moved it stays where it was left and keeps recording until the tape stops.
// Keys (CUT, SOLO, the switches) and the mouse wheel latch in both, as there is nothing to hold.
// Recorded moves play back whenever the tape rolls, AUTO on or off, unless playback is turned off in the setup.
// It runs on the app's timer, so the moves are as fine as the screen's (30 a second); the strips smooth every
// change as they always do, so a ride sounds smooth. A whole pass is one undo step.
#include "Console.h"

#include <functional>

class Automator
{
public:
    enum Mode { touch = 0, latch = 1 };
    enum What { faders = 1, cutSolo = 2, pans = 4, sends = 8, eqFilters = 16, dynamics = 32, other = 64, everything = 127 };

    explicit Automator (Console& c) : console (c) {}

    bool armed = false;                 // AUTO: records what is moved
    int mode = touch;
    int what = faders | cutSolo | pans | sends;
    bool play = true;                   // recorded moves play back

    std::function<void (bool wrote)> onPassEnd;   // the tape stopped: wrote = something was recorded in this pass

    // the app's timer
    void tick()
    {
        if (++sinceCollect >= 15 || params.empty()) collect();
        const bool rolling = console.deck.isRolling();
        if (! rolling)
        {
            if (wasRolling) endPass();
            return;
        }
        const double sr = std::max (1.0, console.deck.transport.sampleRate.load());
        const double pos = (double) console.deck.transport.position.load() / sr;
        if (! wasRolling) { wasRolling = true; wrote = false; lastPos = pos; for (auto& [k, r] : runs) r = {}; }
        if (pos < lastPos - 0.05 || pos > lastPos + 1.0)   // a locate or the loop going round: nobody holds a control over it
        {
            for (auto& [k, r] : runs) { r.touched = false; r.latched = false; }
            lastPos = pos;
        }
        const bool mouse = juce::ModifierKeys::currentModifiers.isAnyMouseButtonDown();
        for (auto& p : params)
        {
            auto& run = runs[{ p.ta.get(), p.key }];
            const float cur = p.get();
            const bool changed = run.known && differs (cur, run.seen);
            if (armed && (what & p.cat) != 0 && changed && ! run.touched && ! run.latched)
            {
                auto& lane = p.ta->lanes[p.key];
                lane.stepped = p.stepped;
                lane.mark (lastPos, run.seen);   // the value from before the move holds up to where it started
                if (mode == latch || ! mouse || p.stepped) run.latched = true; else run.touched = true;
            }
            if (run.touched && ! mouse)   // let go: the moves already there take over again from here
            {
                p.ta->lanes[p.key].write (lastPos, pos, cur);
                run.touched = false;
                run.seen = cur; run.known = true;
                wrote = true;
                continue;
            }
            if (run.touched || run.latched)
            {
                p.ta->lanes[p.key].write (lastPos, pos, cur);
                run.seen = cur; run.known = true;
                wrote = true;
                continue;
            }
            const auto it = p.ta->lanes.find (p.key);
            if (play && it != p.ta->lanes.end() && ! it->second.pts.empty())
            {
                const float v = it->second.at (pos);
                if (differs (v, cur)) p.set (v);
                run.seen = v;
            }
            else run.seen = cur;
            run.known = true;
        }
        lastPos = pos;
    }

    // while this is true the app leaves undo alone: the moves it plays are not edits
    bool busy() const { return wasRolling && (armed || (play && anyLanes())); }

    bool anyLanes() const
    {
        for (auto* t : tracks()) if (! t->empty()) return true;
        return false;
    }
    void clearAll() { for (auto* t : tracks()) t->clear(); runs.clear(); }

    // what the setup's choices are called
    static juce::String whatName (int bit)
    {
        switch (bit)
        {
            case faders:    return "Faders";
            case cutSolo:   return "CUT and SOLO";
            case pans:      return "Pans";
            case sends:     return "Sends";
            case eqFilters: return "EQ and filters";
            case dynamics:  return "Dynamics";
            case other:     return "Input, phase and drive";
            default:        return {};
        }
    }

private:
    struct Param
    {
        std::shared_ptr<autom::TrackAuto> ta;
        std::string key;
        int cat = faders;
        bool stepped = false;
        std::function<float()> get;
        std::function<void (float)> set;
    };
    struct Run { float seen = 0; bool known = false, touched = false, latched = false; };

    Console& console;
    std::vector<Param> params;
    std::map<std::pair<const void*, std::string>, Run> runs;
    int sinceCollect = 0;
    bool wasRolling = false, wrote = false;
    double lastPos = 0;

    static bool differs (float a, float b) { return std::abs (a - b) > 1.0e-5f * std::max (1.0f, std::abs (a)); }

    std::vector<autom::TrackAuto*> tracks() const
    {
        std::vector<autom::TrackAuto*> v;
        for (auto& s : console.sections) for (auto& ch : s.channels) v.push_back (ch.autom.get());
        for (auto& t : console.instruments) v.push_back (t.autom.get());
        for (auto& b : console.buses) v.push_back (b.autom.get());
        v.push_back (console.masterAuto.get());
        return v;
    }

    void endPass()
    {
        wasRolling = false;
        for (auto& [k, r] : runs) r = {};
        if (onPassEnd) onPassEnd (wrote);
        wrote = false;
    }

    static int categoryOf (const std::string& n)
    {
        static const char* eq[] = { "hpf", "lpf", "eq", "voicing", "lfDb", "lfHz", "lfBell", "lmfDb", "lmfHz", "lmfQ", "hmfDb", "hmfHz", "hmfQ",
                                    "hfDb", "hfHz", "hfBell", "lustre", "lustreDb" };
        static const char* dyn[] = { "dyn", "compThresh", "compRatio", "compRelease", "compFast", "gateThresh", "gateRange", "gateRelease",
                                     "expander", "dynPreEq", "compPeak", "gateHold" };
        for (auto* e : eq) if (n == e) return eqFilters;
        for (auto* d : dyn) if (n == d) return dynamics;
        return other;
    }

    // every control of a strip, by the names the session saves them under
    struct Collect
    {
        std::vector<Param>& out;
        std::shared_ptr<autom::TrackAuto> ta;
        std::shared_ptr<mdaw::GraphiteStrip> strip;
        void operator() (const char* n, std::atomic<float>& a) const
        {
            auto* p = &a; auto keep = strip;
            out.push_back ({ ta, std::string ("strip.") + n, categoryOf (n), false, [p, keep] { return p->load(); }, [p, keep] (float v) { p->store (v); } });
        }
        void operator() (const char* n, std::atomic<bool>& a) const
        {
            auto* p = &a; auto keep = strip;
            out.push_back ({ ta, std::string ("strip.") + n, categoryOf (n), true, [p, keep] { return p->load() ? 1.0f : 0.0f; }, [p, keep] (float v) { p->store (v > 0.5f); } });
        }
        void operator() (const char* n, std::atomic<int>& a) const
        {
            auto* p = &a; auto keep = strip;
            out.push_back ({ ta, std::string ("strip.") + n, categoryOf (n), true, [p, keep] { return (float) p->load(); }, [p, keep] (float v) { p->store ((int) std::lround (v)); } });
        }
    };

    void addFader (const std::shared_ptr<autom::TrackAuto>& ta, const std::shared_ptr<mdaw::PlainChannel>& dsp)
    {
        auto d = dsp;
        params.push_back ({ ta, "fader", faders, false, [d] { return d->faderDb.load(); }, [d] (float v) { d->faderDb = v; } });
        params.push_back ({ ta, "pan", pans, false, [d] { return d->pan.load(); }, [d] (float v) { d->pan = v; } });
        params.push_back ({ ta, "mute", cutSolo, true, [d] { return d->mute.load() ? 1.0f : 0.0f; }, [d] (float v) { d->mute = v > 0.5f; } });
        params.push_back ({ ta, "solo", cutSolo, true, [d] { return d->solo.load() ? 1.0f : 0.0f; }, [d] (float v) { d->setSolo (v > 0.5f); } });
    }
    void addSends (const std::shared_ptr<autom::TrackAuto>& ta, const std::shared_ptr<mdaw::SendNode>& sn)
    {
        if (sn == nullptr) return;
        for (int k = 0; k < mdaw::SendNode::kSends; ++k)
        {
            auto s = sn;
            params.push_back ({ ta, "send" + std::to_string (k + 1), sends, false,
                                [s, k] { return s->levelDb[(size_t) k].load(); }, [s, k] (float v) { s->levelDb[(size_t) k] = v; } });
        }
    }

    void collect()
    {
        sinceCollect = 0;
        params.clear();
        for (auto& s : console.sections)
            for (auto& ch : s.channels)
            {
                addFader (ch.autom, ch.dsp); addSends (ch.autom, ch.sends);
                ch.strip->visit (Collect { params, ch.autom, ch.strip });
            }
        for (auto& t : console.instruments)
        {
            addFader (t.autom, t.dsp); addSends (t.autom, t.sends);
            t.strip->visit (Collect { params, t.autom, t.strip });
        }
        for (auto& b : console.buses)
        {
            addFader (b.autom, b.dsp);
            b.strip->visit (Collect { params, b.autom, b.strip });
        }
        auto m = console.master;
        params.push_back ({ console.masterAuto, "fader", faders, false, [m] { return m->faderDb.load(); }, [m] (float v) { m->faderDb = v; } });
    }
};
