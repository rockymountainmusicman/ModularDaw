#pragma once

// The console: SECTIONS of channels (Drums, Guitars, Vocals ...), each as large as it needs to be, a mix bus with an
// insert point, a master fader, and the patchbay. Sections and channels can be added and removed while audio runs.
//
// Every jack is normalled so the desk plays with nothing patched:
//   In n  > Tape n            channel n (counted across all sections, left to right) hears device input n, through its
//   Tape n > channel n        tape track: the tape passes the input, records it, or plays it back (TapeDeck.h)
//   Ins n                     the channel's insert send (after the Graphite E EQ and dynamics) to its insert slots
//                             (InsertRack.h); patch it to take the channel through outboard instead
//   channel out > Mix         patch the top jack to take the channel off the mix and send it elsewhere
//   Mix insert send > return  half-normal: patch the top jack to mult the mix off without breaking it
#include "engine/Engine.h"
#include "engine/Patchbay.h"
#include "engine/ConsoleModules.h"
#include "engine/GraphiteE.h"
#include "TapeDeck.h"
#include "Freeze.h"
#include "InsertRack.h"

struct Console
{
    static constexpr int kDeviceInputs = 64;
    static constexpr int kMaxChannels = 64;

    struct Channel
    {
        std::shared_ptr<mdaw::GraphiteStrip> strip;   // input, filters, dynamics, EQ
        std::shared_ptr<InsertRack> rack;             // insert slots
        std::shared_ptr<mdaw::PlainChannel> dsp;      // pan, fader, mute, meter
        std::shared_ptr<TapeTrack> tape;
        std::shared_ptr<mdaw::SendNode> sends;       // aux sends 1-4, to aux buses 1-4
        int node = -1, stripNode = -1, rackNode = -1, tapeNode = -1, sendNode = -1, inPair = -1, tapePair = -1, insPair = -1, outPair = -1;
    };

    // An aux bus: sums its sends and its "in" jack, then a full Graphite E strip, inserts and a fader, normalled to the mix.
    struct Bus
    {
        std::string name;
        std::shared_ptr<mdaw::SumNode> sum;
        std::shared_ptr<mdaw::GraphiteStrip> strip;
        std::shared_ptr<InsertRack> rack;
        std::shared_ptr<mdaw::PlainChannel> dsp;
        std::shared_ptr<FreezePlayer> freeze;   // plays the bus's render in place of its strip and inserts when frozen
        int sumNode = -1, stripNode = -1, rackNode = -1, freezeNode = -1, node = -1, inPair = -1, outPair = -1;
    };
    static constexpr int kMaxBuses = 8;
    std::vector<Bus> buses;

    // An outboard unit in the 19-inch rack: one VST3, NAM, IR or utility, with open jacks of its own on the patchbay
    // (top = its output, bottom = its input). Nothing reaches it until it is patched, as with real outboard.
    struct Outboard
    {
        std::shared_ptr<InsertRack> rack;   // slot 0 holds the unit
        int node = -1, pair = -1;
    };
    static constexpr int kMaxOutboard = 24;
    std::vector<Outboard> outboard;
    struct Section { std::string name; std::vector<Channel> channels; };

    TapeDeck deck;
    mdaw::Engine engine { kDeviceInputs, 1 };
    mdaw::Patchbay bay { engine.graph() };
    std::vector<Section> sections;

    std::shared_ptr<mdaw::MasterFader> master = std::make_shared<mdaw::MasterFader>();
    std::shared_ptr<mdaw::GraphiteBusComp> busComp = std::make_shared<mdaw::GraphiteBusComp>();
    int mixSum = -1, busCompNode = -1, masterNode = -1, insertPair = -1, mults = 2;

    Console()
    {
        engine.setThreads (mdaw::Engine::suggestedThreads());   // independent channels and buses run on several cores
        auto& g = engine.graph();
        mixSum = engine.add (std::make_shared<mdaw::SumNode>(), "Mix");
        busCompNode = engine.add (busComp, "Bus comp");
        masterNode = engine.add (master, "Master");
        g.connect ({ { mixSum, 0 }, { busCompNode, 0 } });
        g.connect ({ { masterNode, 0 }, { engine.outputNode(), 0 } });
        insertPair = bay.addPair ({ "Mix ins", { busCompNode, 0 }, { masterNode, 0 }, mdaw::Normal::halfNormal });
        for (int m = 0; m < mults; ++m) bay.addMult (std::make_shared<mdaw::MultNode>());
        addSection ("Tracks", 8);
    }

    int totalChannels() const
    {
        int n = 0;
        for (auto& s : sections) n += (int) s.channels.size();
        return n;
    }

    int room() const { return kMaxChannels - totalChannels(); }

    // returns false if there is no room for that many channels
    bool addSection (const std::string& name, int count)
    {
        if (count < 1 || count > room()) return false;
        sections.push_back ({ name.empty() ? "Section " + std::to_string (sections.size() + 1) : name, {} });
        return addChannels ((int) sections.size() - 1, count);
    }

    bool addChannels (int section, int count)
    {
        if (section < 0 || section >= (int) sections.size() || count < 1 || count > room()) return false;
        for (int i = 0; i < count; ++i)
        {
            Channel ch;
            ch.strip = std::make_shared<mdaw::GraphiteStrip>();
            ch.rack = std::make_shared<InsertRack>();
            ch.dsp = std::make_shared<mdaw::PlainChannel>();
            ch.tape = std::make_shared<TapeTrack> (deck.transport);
            ch.stripNode = engine.add (ch.strip, "Strip");
            ch.rackNode = engine.add (ch.rack, "Inserts");
            ch.node = engine.add (ch.dsp, "Fader");
            ch.tapeNode = engine.add (ch.tape, "Tape");
            ch.sends = std::make_shared<mdaw::SendNode>();
            ch.sends->mute = &ch.dsp->mute;
            ch.sendNode = engine.add (ch.sends, "Sends");
            engine.graph().connect ({ { ch.rackNode, 0 }, { ch.node, 0 } });
            engine.graph().connect ({ { ch.rackNode, 0 }, { ch.sendNode, 0 } });   // pre-fader
            engine.graph().connect ({ { ch.node, 0 }, { ch.sendNode, 1 } });       // post-fader
            ch.inPair = bay.addPair ({ "", { -1, 0 }, { ch.tapeNode, 0 }, mdaw::Normal::normalled });
            ch.tapePair = bay.addPair ({ "", { ch.tapeNode, 0 }, { ch.stripNode, 0 }, mdaw::Normal::normalled });
            ch.insPair = bay.addPair ({ "", { ch.stripNode, 0 }, { ch.rackNode, 0 }, mdaw::Normal::normalled });
            ch.outPair = bay.addPair ({ "", { ch.node, 0 }, { mixSum, 0 }, mdaw::Normal::normalled });
            sections[(size_t) section].channels.push_back (ch);
        }
        renumber();
        return true;
    }

    // removes the section's last channel; an emptied section goes too
    void removeChannel (int section)
    {
        if (section < 0 || section >= (int) sections.size()) return;
        auto& chans = sections[(size_t) section].channels;
        if (! chans.empty()) { drop (chans.back()); chans.pop_back(); }
        if (chans.empty()) sections.erase (sections.begin() + section);
        renumber();
    }

    void removeSection (int section)
    {
        if (section < 0 || section >= (int) sections.size()) return;
        for (auto& ch : sections[(size_t) section].channels) drop (ch);
        sections.erase (sections.begin() + section);
        renumber();
    }

    void renameSection (int section, const std::string& name)
    {
        if (section < 0 || section >= (int) sections.size() || name.empty()) return;
        sections[(size_t) section].name = name;
        renumber();
    }

    // the order the patchbay shows its pairs: inputs, channel outs, mix insert
    std::vector<int> displayPairs() const
    {
        std::vector<int> v;
        for (auto& s : sections) for (auto& c : s.channels) v.push_back (c.inPair);
        for (auto& s : sections) for (auto& c : s.channels) v.push_back (c.tapePair);
        for (auto& s : sections) for (auto& c : s.channels) v.push_back (c.insPair);
        for (auto& s : sections) for (auto& c : s.channels) v.push_back (c.outPair);
        for (auto& b : buses) v.push_back (b.inPair);
        for (auto& b : buses) v.push_back (b.outPair);
        for (auto& u : outboard) v.push_back (u.pair);
        v.push_back (insertPair);
        return v;
    }

    void commit() { engine.commit(); }

    // ---- aux buses ----
    bool addBus (const std::string& name = {})
    {
        if ((int) buses.size() >= kMaxBuses) return false;
        Bus b;
        b.name = name.empty() ? "Aux " + std::to_string (buses.size() + 1) : name;
        b.sum = std::make_shared<mdaw::SumNode>();
        b.strip = std::make_shared<mdaw::GraphiteStrip>();
        b.rack = std::make_shared<InsertRack>();
        b.dsp = std::make_shared<mdaw::PlainChannel>();
        b.freeze = std::make_shared<FreezePlayer> (deck.transport);
        auto& g = engine.graph();
        b.sumNode = engine.add (b.sum, "Bus in");
        b.stripNode = engine.add (b.strip, "Bus strip");
        b.rackNode = engine.add (b.rack, "Bus inserts");
        b.freezeNode = engine.add (b.freeze, "Bus freeze");
        b.node = engine.add (b.dsp, "Bus fader");
        g.connect ({ { b.sumNode, 0 }, { b.stripNode, 0 } });
        g.connect ({ { b.stripNode, 0 }, { b.rackNode, 0 } });
        g.connect ({ { b.rackNode, 0 }, { b.freezeNode, 0 } });
        g.connect ({ { b.freezeNode, 0 }, { b.node, 0 } });
        b.inPair = bay.addPair ({ "", { -1, 0 }, { b.sumNode, 0 }, mdaw::Normal::open });
        b.outPair = bay.addPair ({ "", { b.node, 0 }, { mixSum, 0 }, mdaw::Normal::normalled });
        buses.push_back (b);
        renumber();
        return true;
    }

    void removeBus (int i)
    {
        if (i < 0 || i >= (int) buses.size()) return;
        auto& b = buses[(size_t) i];
        bay.removePair (b.inPair); bay.removePair (b.outPair);
        for (int id : { b.sumNode, b.stripNode, b.rackNode, b.freezeNode, b.node }) engine.graph().remove (id);
        bay.dropDeadCords();
        buses.erase (buses.begin() + i);
        renumber();
    }

    // ---- outboard rack ----
    bool addOutboard()
    {
        if ((int) outboard.size() >= kMaxOutboard) return false;
        Outboard u;
        u.rack = std::make_shared<InsertRack>();
        u.node = engine.add (u.rack, "Outboard");
        u.pair = bay.addPair ({ "", { u.node, 0 }, { u.node, 0 }, mdaw::Normal::open });
        outboard.push_back (u);
        renumber();
        return true;
    }

    void removeOutboard (int i)
    {
        if (i < 0 || i >= (int) outboard.size()) return;
        bay.removePair (outboard[(size_t) i].pair);
        engine.graph().remove (outboard[(size_t) i].node);
        bay.dropDeadCords();
        outboard.erase (outboard.begin() + i);
        renumber();
    }

    // moves a unit up (-1) or down (+1) the rack; its cords go with it
    void moveOutboard (int i, int dir)
    {
        const int j = i + dir;
        if (i < 0 || j < 0 || i >= (int) outboard.size() || j >= (int) outboard.size()) return;
        std::swap (outboard[(size_t) i], outboard[(size_t) j]);
        renumber();
    }

    // removes every section, bus and outboard unit (sessions rebuild the console from scratch)
    void clear()
    {
        while (! outboard.empty()) removeOutboard ((int) outboard.size() - 1);
        while (! buses.empty()) removeBus ((int) buses.size() - 1);
        while (! sections.empty()) removeSection ((int) sections.size() - 1);
        for (auto c : bay.cords()) bay.unpatch (c.from, c.to);
    }

    std::vector<Channel*> allChannels()
    {
        std::vector<Channel*> v;
        for (auto& s : sections) for (auto& c : s.channels) v.push_back (&c);
        return v;
    }

    // patchbay jacks by role, so saved cords survive pair numbering: "in:3", "tape:3", "ins:3", "out:3", "mixins", "mult:1"
    std::string jackName (const mdaw::Jack& j)
    {
        if (j.kind == mdaw::Jack::mult) return "mult:" + std::to_string (j.index);
        if (j.index == insertPair) return "mixins";
        for (size_t b = 0; b < buses.size(); ++b)
        {
            if (j.index == buses[b].inPair)  return "busin:" + std::to_string (b);
            if (j.index == buses[b].outPair) return "bus:" + std::to_string (b);
        }
        for (size_t u = 0; u < outboard.size(); ++u)
            if (j.index == outboard[u].pair) return "rack:" + std::to_string (u);
        int n = 0;
        for (auto* c : allChannels())
        {
            if (j.index == c->inPair)   return "in:" + std::to_string (n);
            if (j.index == c->tapePair) return "tape:" + std::to_string (n);
            if (j.index == c->insPair)  return "ins:" + std::to_string (n);
            if (j.index == c->outPair)  return "out:" + std::to_string (n);
            ++n;
        }
        return {};
    }

    bool jackFromName (const std::string& name, bool top, mdaw::Jack& out)
    {
        using J = mdaw::Jack;
        const auto colon = name.find (':');
        const std::string role = name.substr (0, colon);
        const int n = colon == std::string::npos ? 0 : std::atoi (name.c_str() + colon + 1);
        if (role == "mult") { if (n < 0 || n >= mults) return false; out = { J::mult, n }; return true; }
        const auto kind = top ? J::top : J::bottom;
        if (role == "mixins") { out = { kind, insertPair }; return true; }
        if (role == "busin" || role == "bus")
        {
            if (n < 0 || n >= (int) buses.size()) return false;
            out = { kind, role == "bus" ? buses[(size_t) n].outPair : buses[(size_t) n].inPair };
            return true;
        }
        if (role == "rack")
        {
            if (n < 0 || n >= (int) outboard.size()) return false;
            out = { kind, outboard[(size_t) n].pair };
            return true;
        }
        auto chans = allChannels();
        if (n < 0 || n >= (int) chans.size()) return false;
        const auto* c = chans[(size_t) n];
        const int pair = role == "in" ? c->inPair : role == "tape" ? c->tapePair : role == "ins" ? c->insPair : role == "out" ? c->outPair : -1;
        if (pair < 0) return false;
        out = { kind, pair };
        return true;
    }

    // message thread, from a timer: frees insert units the audio thread has let go of
    void collect()
    {
        for (auto& s : sections) for (auto& c : s.channels) c.rack->collect();
        for (auto& b : buses) { b.rack->collect(); b.freeze->collect(); }
        for (auto& u : outboard) u.rack->collect();
    }

private:
    void drop (const Channel& ch)
    {
        bay.removePair (ch.inPair);
        bay.removePair (ch.tapePair);
        bay.removePair (ch.insPair);
        bay.removePair (ch.outPair);
        engine.graph().remove (ch.node);
        engine.graph().remove (ch.stripNode);
        engine.graph().remove (ch.rackNode);
        engine.graph().remove (ch.sendNode);
        engine.graph().remove (ch.tapeNode);
        bay.dropDeadCords();
    }

    // send k of every channel feeds aux bus k
    void rewireSends()
    {
        auto& g = engine.graph();
        for (auto& s : sections)
            for (auto& c : s.channels)
                for (int k = 0; k < mdaw::SendNode::kSends; ++k)
                {
                    for (auto& b : buses) g.disconnect ({ c.sendNode, k }, { b.sumNode, 0 });
                    if (k < (int) buses.size()) g.connect ({ { c.sendNode, k }, { buses[(size_t) k].sumNode, 0 } });
                }
    }

    static std::string shortName (const std::string& s)
    {
        return s.substr (0, std::min<size_t> (s.size(), 5));
    }

    // channel n hears device input n; labels follow the sections
    void renumber()
    {
        std::vector<TapeDeck::TrackRef> refs;
        int n = 0;
        for (auto& s : sections)
            for (size_t k = 0; k < s.channels.size(); ++k, ++n)
            {
                auto& in = bay.pair (s.channels[k].inPair);
                in.source = { engine.inputNode(), n };
                in.label = "In " + std::to_string (n + 1);
                bay.pair (s.channels[k].tapePair).label = "Tape " + std::to_string (n + 1);
                bay.pair (s.channels[k].insPair).label = "Ins " + std::to_string (n + 1);
                bay.pair (s.channels[k].outPair).label = shortName (s.name) + " " + std::to_string (k + 1);
                refs.push_back ({ s.channels[k].tape.get(), s.name + " " + std::to_string (k + 1) });
            }
        deck.setTracks (refs);
        for (size_t b = 0; b < buses.size(); ++b)
        {
            bay.pair (buses[b].inPair).label = "A" + std::to_string (b + 1) + " in";
            bay.pair (buses[b].outPair).label = "Aux " + std::to_string (b + 1);
        }
        for (size_t u = 0; u < outboard.size(); ++u) bay.pair (outboard[u].pair).label = "Rack " + std::to_string (u + 1);
        rewireSends();
        bay.apply();
    }
};
