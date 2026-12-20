#pragma once

// Sessions: one folder per session, with Session.mdaw (XML), Reel 1 (the takes) and Assets (copies of NAM and IR files).
// A session holds the sections and every control on every strip, the inserts (VST3 with their state), the bus
// compressor and master, the patchbay cords, and every take with its edits.
#include "Console.h"
#include "InsertHost.h"

namespace session
{
    inline const char* kFileName = "Session.mdaw";

    struct Writer
    {
        juce::XmlElement& x;
        void operator() (const char* n, std::atomic<float>& a) const { x.setAttribute (n, a.load()); }
        void operator() (const char* n, std::atomic<bool>& a) const  { x.setAttribute (n, a.load()); }
        void operator() (const char* n, std::atomic<int>& a) const   { x.setAttribute (n, a.load()); }
    };
    struct Reader
    {
        const juce::XmlElement& x;
        void operator() (const char* n, std::atomic<float>& a) const { if (x.hasAttribute (n)) a = (float) x.getDoubleAttribute (n); }
        void operator() (const char* n, std::atomic<bool>& a) const  { if (x.hasAttribute (n)) a = x.getBoolAttribute (n); }
        void operator() (const char* n, std::atomic<int>& a) const   { if (x.hasAttribute (n)) a = x.getIntAttribute (n); }
    };

    // the folder a new session saves into (the one the tape is already recording into, if any)
    inline juce::File folderFor (Console& c)
    {
        c.deck.ensureFolder();
        return c.deck.reelFolder().getParentDirectory();
    }

    inline bool save (Console& c, InsertHost& host, const juce::File& file, juce::String& err)
    {
        const auto dir = file.getParentDirectory();
        dir.createDirectory();
        juce::XmlElement root ("ModularDawSession");
        root.setAttribute ("version", 1);
        root.setAttribute ("sampleRate", c.deck.transport.sampleRate.load());
        root.setAttribute ("position", juce::String (c.deck.transport.position.load()));
        root.setAttribute ("reel", c.deck.reelFolder().getRelativePathFrom (dir));

        for (auto& s : c.sections)
        {
            auto* sx = root.createNewChildElement ("Section");
            sx->setAttribute ("name", juce::String (s.name));
            for (auto& ch : s.channels)
            {
                auto* cx = sx->createNewChildElement ("Channel");
                ch.strip->visit (Writer { *cx->createNewChildElement ("Strip") });
                auto* fx = cx->createNewChildElement ("Fader");
                fx->setAttribute ("db", ch.dsp->faderDb.load()); fx->setAttribute ("pan", ch.dsp->pan.load()); fx->setAttribute ("mute", ch.dsp->mute.load());
                const auto& units = ch.rack->units();
                for (int i = 0; i < InsertRack::kSlots; ++i)
                    if (auto& u = units[(size_t) i])
                    {
                        auto ix = host.saveUnit (*u, dir);
                        ix->setAttribute ("slot", i);
                        cx->addChildElement (ix.release());
                    }
                for (auto& t : ch.tape->takes->takes)
                {
                    auto* tx = cx->createNewChildElement ("Take");
                    tx->setAttribute ("file", t->file.getRelativePathFrom (dir));
                    tx->setAttribute ("start", juce::String (t->start)); tx->setAttribute ("offset", juce::String (t->offset));
                    tx->setAttribute ("length", juce::String (t->length));
                    tx->setAttribute ("fadeIn", juce::String (t->fadeIn)); tx->setAttribute ("fadeOut", juce::String (t->fadeOut));
                    tx->setAttribute ("muted", t->muted.load());
                }
            }
        }
        c.busComp->visit (Writer { *root.createNewChildElement ("BusComp") });
        root.createNewChildElement ("Master")->setAttribute ("db", c.master->faderDb.load());
        for (auto& cord : c.bay.cords())
        {
            auto* x = root.createNewChildElement ("Cord");
            x->setAttribute ("from", juce::String (c.jackName (cord.from)));
            x->setAttribute ("to", juce::String (c.jackName (cord.to)));
        }
        if (! root.writeTo (file)) { err = "Could not write " + file.getFullPathName(); return false; }
        return true;
    }

    // rebuilds the console from a session; problems that did not stop the load (a missing plugin or file) go in warnings
    inline bool load (Console& c, InsertHost& host, const juce::File& file, juce::String& err, juce::StringArray& warnings)
    {
        auto root = juce::XmlDocument::parse (file);
        if (root == nullptr || ! root->hasTagName ("ModularDawSession")) { err = file.getFileName() + " is not a Modular DAW session."; return false; }
        const auto dir = file.getParentDirectory();

        c.deck.stop();
        host.closeAll();
        c.clear();

        for (auto* sx : root->getChildWithTagNameIterator ("Section"))
        {
            const int count = sx->getNumChildElements() == 0 ? 0 : [&] { int n = 0; for (auto* x : sx->getChildWithTagNameIterator ("Channel")) { (void) x; ++n; } return n; }();
            if (count == 0 || ! c.addSection (sx->getStringAttribute ("name").toStdString(), count)) continue;
            auto& sec = c.sections.back();
            int k = 0;
            for (auto* cx : sx->getChildWithTagNameIterator ("Channel"))
            {
                auto& ch = sec.channels[(size_t) k++];
                if (auto* x = cx->getChildByName ("Strip")) ch.strip->visit (Reader { *x });
                if (auto* x = cx->getChildByName ("Fader"))
                {
                    ch.dsp->faderDb = (float) x->getDoubleAttribute ("db"); ch.dsp->pan = (float) x->getDoubleAttribute ("pan");
                    ch.dsp->mute = x->getBoolAttribute ("mute");
                }
                for (auto* ix : cx->getChildWithTagNameIterator ("Insert"))
                {
                    const auto w = host.restoreUnit (*ch.rack, ix->getIntAttribute ("slot"), *ix, dir);
                    if (w.isNotEmpty()) warnings.add (w);
                }
                auto list = std::make_shared<TakeList>();
                for (auto* tx : cx->getChildWithTagNameIterator ("Take"))
                {
                    const auto f = dir.getChildFile (tx->getStringAttribute ("file"));
                    auto t = c.deck.restoreTake (f, tx->getStringAttribute ("start").getLargeIntValue(), tx->getStringAttribute ("offset").getLargeIntValue(),
                                                 tx->getStringAttribute ("length").getLargeIntValue(), tx->getStringAttribute ("fadeIn").getLargeIntValue(),
                                                 tx->getStringAttribute ("fadeOut").getLargeIntValue(), tx->getBoolAttribute ("muted"));
                    if (t != nullptr) list->takes.push_back (t);
                    else warnings.add (f.getFileName() + ": take not found");
                }
                ch.tape->publish (list);
            }
        }
        if (c.sections.empty()) c.addSection ("Tracks", 8);

        if (auto* x = root->getChildByName ("BusComp")) c.busComp->visit (Reader { *x });
        if (auto* x = root->getChildByName ("Master")) c.master->faderDb = (float) x->getDoubleAttribute ("db");
        for (auto* x : root->getChildWithTagNameIterator ("Cord"))
        {
            mdaw::Jack from, to;
            if (c.jackFromName (x->getStringAttribute ("from").toStdString(), true, from) && c.jackFromName (x->getStringAttribute ("to").toStdString(), false, to))
                c.bay.patch ({ from, to });
        }

        c.deck.setFolder (dir.getChildFile (root->getStringAttribute ("reel", "Reel 1")));
        c.deck.locate (root->getStringAttribute ("position").getLargeIntValue());
        const double savedRate = root->getDoubleAttribute ("sampleRate");
        if (savedRate > 0 && std::abs (savedRate - c.deck.transport.sampleRate.load()) > 1.0)
            warnings.add ("The session was recorded at " + juce::String (savedRate / 1000.0, 1) + " kHz and the interface runs at "
                          + juce::String (c.deck.transport.sampleRate.load() / 1000.0, 1) + " kHz: set Audio settings to match, or the tape plays at the wrong speed.");
        return true;
    }
}
