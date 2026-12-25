#pragma once

// Copy one track's settings and paste them onto others: filters, dynamics, EQ, inserts (VST3 with their state, NAM, IR),
// pan, the aux sends, and the routing (cords from the track's out jack, for example into a bus). The fader level, mute,
// record arm and the takes stay as they are on each track.
#include "Console.h"
#include "InsertHost.h"
#include "Session.h"

namespace trackcopy
{
    enum Part { filters = 1, dynamics = 2, eq = 4, inserts = 8, sends = 16, routing = 32, all = 63 };

    // which part a strip control belongs to (by its session name)
    inline int partOf (const juce::String& n)
    {
        if (n == "input" || n == "phase" || n == "hpf" || n == "lpf") return filters;
        if (n == "dyn" || n == "dynPreEq" || n == "expander" || n.startsWith ("comp") || n.startsWith ("gate")) return dynamics;
        return eq;
    }

    // reads only the controls of the parts asked for
    struct PartReader
    {
        const juce::XmlElement& x;
        int parts;
        template <typename T> void operator() (const char* n, std::atomic<T>& a) const
        {
            if ((partOf (n) & parts) != 0) session::Reader { x } (n, a);
        }
    };

    inline std::unique_ptr<juce::XmlElement> copy (Console& c, Console::Channel& ch, InsertHost& host)
    {
        auto x = std::make_unique<juce::XmlElement> ("TrackSettings");
        ch.strip->visit (session::Writer { *x->createNewChildElement ("Strip") });
        x->setAttribute ("pan", ch.dsp->pan.load());
        session::saveInserts (*ch.rack, host, juce::File(), *x);
        auto* sx = x->createNewChildElement ("Sends");
        for (int k = 0; k < mdaw::SendNode::kSends; ++k)
        {
            sx->setAttribute ("level" + juce::String (k + 1), ch.sends->levelDb[(size_t) k].load());
            sx->setAttribute ("pre" + juce::String (k + 1), ch.sends->pre[(size_t) k].load());
        }
        if (ch.route != 0) x->setAttribute ("assign", (int) ch.route);
        const mdaw::Jack out { mdaw::Jack::top, ch.outPair };
        for (auto& cord : c.bay.cords())
            if (cord.from == out)
                x->createNewChildElement ("Route")->setAttribute ("to", juce::String (c.jackName (cord.to)));
        return x;
    }

    // returns what could not be pasted (a plugin that failed to load, a cord that would close a loop)
    inline juce::StringArray paste (Console& c, Console::Channel& ch, InsertHost& host, const juce::XmlElement& x, int parts)
    {
        juce::StringArray problems;
        if (auto* sx = x.getChildByName ("Strip")) ch.strip->visit (PartReader { *sx, parts });
        if ((parts & eq) != 0 && x.hasAttribute ("pan")) ch.dsp->pan = (float) x.getDoubleAttribute ("pan");
        if ((parts & inserts) != 0)
        {
            host.forget (*ch.rack);
            for (int i = 0; i < InsertRack::kSlots; ++i) ch.rack->set (i, nullptr);
            session::restoreInserts (*ch.rack, host, juce::File(), x, problems);
        }
        if ((parts & sends) != 0)
            if (auto* sx = x.getChildByName ("Sends"))
                for (int k = 0; k < mdaw::SendNode::kSends; ++k)
                {
                    ch.sends->levelDb[(size_t) k] = (float) sx->getDoubleAttribute ("level" + juce::String (k + 1), -90.0);
                    ch.sends->pre[(size_t) k] = sx->getBoolAttribute ("pre" + juce::String (k + 1));
                }
        if ((parts & routing) != 0)
        {
            const mdaw::Jack out { mdaw::Jack::top, ch.outPair };
            std::vector<mdaw::Cord> old;
            for (auto& cord : c.bay.cords()) if (cord.from == out) old.push_back (cord);
            for (auto& cord : old) c.bay.unpatch (cord.from, cord.to);
            ch.route = (uint32_t) x.getIntAttribute ("assign", 0);
            c.rewireRoutes();
            for (auto* rx : x.getChildWithTagNameIterator ("Route"))
            {
                mdaw::Jack to;
                const auto name = rx->getStringAttribute ("to");
                if (! c.jackFromName (name.toStdString(), false, to)) { problems.add (name + ": no such jack"); continue; }
                if (! c.bay.patch ({ out, to })) problems.add ("Could not patch to " + name + " (it would make a loop)");
            }
        }
        c.commit();
        return problems;
    }
}
