#pragma once

// Sessions: one folder per session, with Session.mdaw (XML), Reel 1 (the takes) and Assets (copies of NAM and IR files).
// A session holds the sections and every control on every strip, the inserts (VST3 with their state), the bus
// compressor and master, the aux sends and buses (and their freezes), the instrument tracks, the outboard rack, the patchbay cords, and every take with its edits.
#include "Render.h"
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

    inline void saveInserts (InsertRack& rack, InsertHost& host, const juce::File& dir, juce::XmlElement& parent)
    {
        const auto& units = rack.units();
        for (int i = 0; i < InsertRack::kSlots; ++i)
            if (auto& u = units[(size_t) i])
            {
                auto ix = host.saveUnit (*u, dir);
                ix->setAttribute ("slot", i);
                parent.addChildElement (ix.release());
            }
    }

    inline void restoreInserts (InsertRack& rack, InsertHost& host, const juce::File& dir, const juce::XmlElement& parent, juce::StringArray& warnings)
    {
        for (auto* ix : parent.getChildWithTagNameIterator ("Insert"))
        {
            const auto w = host.restoreUnit (rack, ix->getIntAttribute ("slot"), *ix, dir);
            if (w.isNotEmpty()) warnings.add (w);
        }
    }

    inline bool save (Console& c, InsertHost& host, const juce::File& file, juce::String& err)
    {
        const auto dir = file.getParentDirectory();
        dir.createDirectory();
        juce::XmlElement root ("ModularDawSession");
        root.setAttribute ("version", 1);
        root.setAttribute ("sampleRate", c.deck.transport.sampleRate.load());
        root.setAttribute ("position", juce::String (c.deck.transport.position.load()));
        root.setAttribute ("bpm", HostPlayHead::get().bpm.load());
        root.setAttribute ("timeSig", juce::String (HostPlayHead::get().numerator.load()) + "/" + juce::String (HostPlayHead::get().denominator.load()));
        root.setAttribute ("reel", c.deck.reelFolder().getRelativePathFrom (dir));
        root.setAttribute ("loopStart", juce::String (c.deck.transport.loopStart.load()));
        root.setAttribute ("loopEnd", juce::String (c.deck.transport.loopEnd.load()));
        root.setAttribute ("loopOn", c.deck.transport.loopOn.load());

        for (auto& s : c.sections)
        {
            auto* sx = root.createNewChildElement ("Section");
            sx->setAttribute ("name", juce::String (s.name));
            for (auto& ch : s.channels)
            {
                auto* cx = sx->createNewChildElement ("Channel");
                if (! ch.label.empty()) cx->setAttribute ("name", juce::String (ch.label));
                if (ch.freeze->frozen()) cx->setAttribute ("frozen", ch.freeze->file.getRelativePathFrom (dir));
                ch.strip->visit (Writer { *cx->createNewChildElement ("Strip") });
                auto* fx = cx->createNewChildElement ("Fader");
                fx->setAttribute ("db", ch.dsp->faderDb.load()); fx->setAttribute ("pan", ch.dsp->pan.load()); fx->setAttribute ("mute", ch.dsp->mute.load()); if (ch.dsp->solo.load()) fx->setAttribute ("solo", true);
                saveInserts (*ch.rack, host, dir, *cx);
                auto* snx = cx->createNewChildElement ("Sends");
                for (int k = 0; k < mdaw::SendNode::kSends; ++k)
                {
                    snx->setAttribute ("level" + juce::String (k + 1), ch.sends->levelDb[(size_t) k].load());
                    snx->setAttribute ("pre" + juce::String (k + 1), ch.sends->pre[(size_t) k].load());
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
        for (auto& b : c.buses)
        {
            auto* bx = root.createNewChildElement ("Bus");
            bx->setAttribute ("name", juce::String (b.name));
            b.strip->visit (Writer { *bx->createNewChildElement ("Strip") });
            auto* fx = bx->createNewChildElement ("Fader");
            fx->setAttribute ("db", b.dsp->faderDb.load()); fx->setAttribute ("pan", b.dsp->pan.load()); fx->setAttribute ("mute", b.dsp->mute.load()); if (b.dsp->solo.load()) fx->setAttribute ("solo", true);
            saveInserts (*b.rack, host, dir, *bx);
            if (b.freeze->frozen()) bx->setAttribute ("frozen", b.freeze->file.getRelativePathFrom (dir));
        }
        for (auto& t : c.instruments)
        {
            auto* ix = root.createNewChildElement ("Instrument");
            ix->setAttribute ("name", juce::String (t.name));
            ix->setAttribute ("listening", t.src->listening.load());
            if (t.freeze->frozen()) ix->setAttribute ("frozen", t.freeze->file.getRelativePathFrom (dir));
            for (auto& clip : t.src->midi.list().clips) midixml::save (*clip, *ix);
            if (auto u = t.src->unit())
            {
                auto px = host.saveUnit (*u, dir);
                px->setTagName ("Plugin");
                ix->addChildElement (px.release());
            }
            t.strip->visit (Writer { *ix->createNewChildElement ("Strip") });
            auto* fx = ix->createNewChildElement ("Fader");
            fx->setAttribute ("db", t.dsp->faderDb.load()); fx->setAttribute ("pan", t.dsp->pan.load()); fx->setAttribute ("mute", t.dsp->mute.load()); if (t.dsp->solo.load()) fx->setAttribute ("solo", true);
            saveInserts (*t.rack, host, dir, *ix);
            auto* snx = ix->createNewChildElement ("Sends");
            for (int k = 0; k < mdaw::SendNode::kSends; ++k)
            {
                snx->setAttribute ("level" + juce::String (k + 1), t.sends->levelDb[(size_t) k].load());
                snx->setAttribute ("pre" + juce::String (k + 1), t.sends->pre[(size_t) k].load());
            }
        }
        auto* ox = root.createNewChildElement ("Outboard");
        for (auto& u : c.outboard) saveInserts (*u.rack, host, dir, *ox->createNewChildElement ("Unit"));
        c.busComp->visit (Writer { *root.createNewChildElement ("BusComp") });
        {
            auto* mx = root.createNewChildElement ("Master");
            mx->setAttribute ("db", c.master->faderDb.load());
            saveInserts (*c.masterRack, host, dir, *mx);   // the master's plugin
        }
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
    // Save As: the session goes to a new folder with copies of everything in its old folder (takes, frozen renders,
    // bounces, NAM and IR assets), so the new folder stands on its own; the old folder is left as it was. Files from
    // outside the old folder (WAVs dropped in from elsewhere) are pointed at where they are. Open newFile afterwards to
    // work on the copy.
    inline bool saveAs (Console& c, InsertHost& host, const juce::File& newFile, juce::String& err)
    {
        const auto oldDir = folderFor (c);
        const auto newDir = newFile.getParentDirectory();
        if (newDir == oldDir) return save (c, host, newFile, err);
        if (newDir.isAChildOf (oldDir)) { err = "Choose a folder outside the current session's folder."; return false; }
        if (newDir.isDirectory() && newDir.getNumberOfChildFiles (juce::File::findFilesAndDirectories) > 0)
        { err = newDir.getFullPathName() + " is not empty: choose a new name."; return false; }

        // the session as it stands, written in the old folder so its paths lead to the files there
        const auto tmp = oldDir.getChildFile ("Save as (temporary).mdaw");
        if (! save (c, host, tmp, err)) return false;
        auto xml = juce::XmlDocument::parse (tmp);
        tmp.deleteFile();
        if (xml == nullptr) { err = "Could not read the session back."; return false; }

        if (! newDir.createDirectory()) { err = "Could not make " + newDir.getFullPathName(); return false; }
        for (auto& f : oldDir.findChildFiles (juce::File::findFilesAndDirectories, false))
        {
            if (f.hasFileExtension ("mdaw")) continue;
            const auto to = newDir.getChildFile (f.getFileName());
            const bool ok = f.isDirectory() ? f.copyDirectoryTo (to) : f.copyFileTo (to);
            if (! ok) { err = "Could not copy " + f.getFullPathName() + " (is the disk full?)"; return false; }
        }

        // anything that pointed outside the old folder keeps pointing at the same file
        std::function<void (juce::XmlElement&)> fix = [&] (juce::XmlElement& e)
        {
            for (auto* name : { "file", "frozen" })
                if (e.hasAttribute (name))
                {
                    const auto f = oldDir.getChildFile (e.getStringAttribute (name));
                    if (! f.isAChildOf (oldDir)) e.setAttribute (name, f.getFullPathName());
                }
            for (auto* child : e.getChildIterator()) fix (*child);
        };
        fix (*xml);
        if (! xml->writeTo (newFile)) { err = "Could not write " + newFile.getFullPathName(); return false; }
        return true;
    }

    inline bool load (Console& c, InsertHost& host, const juce::File& file, juce::String& err, juce::StringArray& warnings)
    {
        auto root = juce::XmlDocument::parse (file);
        if (root == nullptr || ! root->hasTagName ("ModularDawSession")) { err = file.getFileName() + " is not a Modular DAW session."; return false; }
        const auto dir = file.getParentDirectory();

        c.deck.stop();
        host.closeAll();
        c.clear();
        HostPlayHead::get().bpm = root->getDoubleAttribute ("bpm", 120.0);
        {
            const auto sig = root->getStringAttribute ("timeSig", "4/4");
            HostPlayHead::get().numerator = std::max (1, sig.upToFirstOccurrenceOf ("/", false, false).getIntValue());
            HostPlayHead::get().denominator = std::max (1, sig.fromFirstOccurrenceOf ("/", false, false).getIntValue());
        }

        std::vector<std::pair<Console::FreezeRef, juce::File>> frozen;   // applied once every track is in
        int channelIndex = 0;
        for (auto* sx : root->getChildWithTagNameIterator ("Section"))
        {
            const int count = sx->getNumChildElements() == 0 ? 0 : [&] { int n = 0; for (auto* x : sx->getChildWithTagNameIterator ("Channel")) { (void) x; ++n; } return n; }();
            if (count == 0 || ! c.addSection (sx->getStringAttribute ("name").toStdString(), count)) continue;
            auto& sec = c.sections.back();
            int k = 0;
            for (auto* cx : sx->getChildWithTagNameIterator ("Channel"))
            {
                auto& ch = sec.channels[(size_t) k++];
                ch.label = cx->getStringAttribute ("name").toStdString();
                if (cx->hasAttribute ("frozen")) frozen.push_back ({ { Console::FreezeRef::channel, channelIndex }, dir.getChildFile (cx->getStringAttribute ("frozen")) });
                ++channelIndex;
                if (auto* x = cx->getChildByName ("Strip")) ch.strip->visit (Reader { *x });
                if (auto* x = cx->getChildByName ("Fader"))
                {
                    ch.dsp->faderDb = (float) x->getDoubleAttribute ("db"); ch.dsp->pan = (float) x->getDoubleAttribute ("pan");
                    ch.dsp->mute = x->getBoolAttribute ("mute"); ch.dsp->setSolo (x->getBoolAttribute ("solo"));
                }
                restoreInserts (*ch.rack, host, dir, *cx, warnings);
                if (auto* x = cx->getChildByName ("Sends"))
                    for (int a = 0; a < mdaw::SendNode::kSends; ++a)
                    {
                        ch.sends->levelDb[(size_t) a] = (float) x->getDoubleAttribute ("level" + juce::String (a + 1), -90.0);
                        ch.sends->pre[(size_t) a] = x->getBoolAttribute ("pre" + juce::String (a + 1));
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

        for (auto* bx : root->getChildWithTagNameIterator ("Bus"))
        {
            if (! c.addBus (bx->getStringAttribute ("name").toStdString())) break;
            auto& b = c.buses.back();
            if (auto* x = bx->getChildByName ("Strip")) b.strip->visit (Reader { *x });
            if (auto* x = bx->getChildByName ("Fader"))
            {
                b.dsp->faderDb = (float) x->getDoubleAttribute ("db"); b.dsp->pan = (float) x->getDoubleAttribute ("pan");
                b.dsp->mute = x->getBoolAttribute ("mute"); b.dsp->setSolo (x->getBoolAttribute ("solo"));
            }
            restoreInserts (*b.rack, host, dir, *bx, warnings);
            if (bx->hasAttribute ("frozen"))
            {
                const auto f = dir.getChildFile (bx->getStringAttribute ("frozen"));
                if (! BusRender::freeze (c, (int) c.buses.size() - 1, f)) warnings.add (f.getFileName() + ": frozen render not found, the bus plays live");
            }
        }

        for (auto* ix : root->getChildWithTagNameIterator ("Instrument"))
        {
            if (! c.addInstrument (ix->getStringAttribute ("name").toStdString())) break;
            auto& t = c.instruments.back();
            t.src->listening = ix->getBoolAttribute ("listening", true);
            if (ix->hasAttribute ("frozen"))
                frozen.push_back ({ { Console::FreezeRef::instrument, (int) c.instruments.size() - 1 }, dir.getChildFile (ix->getStringAttribute ("frozen")) });
            {
                auto clips = std::make_shared<ClipList>();
                for (auto* cx : ix->getChildWithTagNameIterator ("Clip")) clips->clips.push_back (midixml::load (*cx));
                t.src->midi.publish (clips);
            }
            if (auto* px = ix->getChildByName ("Plugin"))
            {
                juce::String e;
                if (auto u = host.makeVst3 (*px, t.src->sampleRate(), t.src->blockSize(), e)) t.src->setUnit (u);
                else warnings.add (e);
            }
            if (auto* x = ix->getChildByName ("Strip")) t.strip->visit (Reader { *x });
            if (auto* x = ix->getChildByName ("Fader"))
            {
                t.dsp->faderDb = (float) x->getDoubleAttribute ("db"); t.dsp->pan = (float) x->getDoubleAttribute ("pan");
                t.dsp->mute = x->getBoolAttribute ("mute"); t.dsp->setSolo (x->getBoolAttribute ("solo"));
            }
            restoreInserts (*t.rack, host, dir, *ix, warnings);
            if (auto* x = ix->getChildByName ("Sends"))
                for (int a = 0; a < mdaw::SendNode::kSends; ++a)
                {
                    t.sends->levelDb[(size_t) a] = (float) x->getDoubleAttribute ("level" + juce::String (a + 1), -90.0);
                    t.sends->pre[(size_t) a] = x->getBoolAttribute ("pre" + juce::String (a + 1));
                }
        }
        if (auto* ox = root->getChildByName ("Outboard"))
            for (auto* ux : ox->getChildWithTagNameIterator ("Unit"))
            {
                if (! c.addOutboard()) break;
                restoreInserts (*c.outboard.back().rack, host, dir, *ux, warnings);
            }
        if (auto* x = root->getChildByName ("BusComp")) c.busComp->visit (Reader { *x });
        if (auto* x = root->getChildByName ("Master"))
        {
            c.master->faderDb = (float) x->getDoubleAttribute ("db");
            restoreInserts (*c.masterRack, host, dir, *x, warnings);
        }
        for (auto* x : root->getChildWithTagNameIterator ("Cord"))
        {
            mdaw::Jack from, to;
            if (c.jackFromName (x->getStringAttribute ("from").toStdString(), true, from) && c.jackFromName (x->getStringAttribute ("to").toStdString(), false, to))
                c.bay.patch ({ from, to });
        }

        c.refreshNames();   // channel names from the reel
        for (auto& [ref, f] : frozen)
            if (! FreezeRender::freeze (c, ref, f)) warnings.add (f.getFileName() + ": frozen render not found, the track plays live");
        c.deck.transport.loopOn = false;
        c.deck.transport.loopEnd = std::max<int64_t> (0, root->getStringAttribute ("loopEnd").getLargeIntValue());
        c.deck.transport.loopStart = std::clamp<int64_t> (root->getStringAttribute ("loopStart").getLargeIntValue(), 0, c.deck.transport.loopEnd.load());
        c.deck.transport.loopOn = root->getBoolAttribute ("loopOn") && c.deck.transport.hasArea();
        c.deck.setFolder (dir.getChildFile (root->getStringAttribute ("reel", "Reel 1")));
        c.deck.locate (root->getStringAttribute ("position").getLargeIntValue());
        c.deck.clearHistory();   // opening a session is not a step to undo
        const double savedRate = root->getDoubleAttribute ("sampleRate");
        if (savedRate > 0 && std::abs (savedRate - c.deck.transport.sampleRate.load()) > 1.0)
            warnings.add ("The session was recorded at " + juce::String (savedRate / 1000.0, 1) + " kHz and the interface runs at "
                          + juce::String (c.deck.transport.sampleRate.load() / 1000.0, 1) + " kHz: set Audio settings to match, or the tape plays at the wrong speed.");
        return true;
    }
}
