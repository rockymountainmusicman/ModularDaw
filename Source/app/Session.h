#pragma once
#include "PortablePath.h"
#include <map>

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

    // The console as undo keeps it (History.h): no takes or clips (the deck keeps those), and the units in the racks
    // held by reference instead of saved, so a step costs no plugin state and puts back the very same plugin.
    struct Live { std::vector<std::shared_ptr<InsertUnit>> units; };

    inline void saveInserts (InsertRack& rack, InsertHost& host, const juce::File& dir, juce::XmlElement& parent, Live* live = nullptr)
    {
        const auto& units = rack.units();
        if (rack.keyBus.load() >= 0) parent.setAttribute ("key", rack.keyBus.load());   // the aux bus that keys it
        for (int i = 0; i < InsertRack::kSlots; ++i)
            if (auto& u = units[(size_t) i])
            {
                std::unique_ptr<juce::XmlElement> ix;
                if (live != nullptr)
                {
                    ix = std::make_unique<juce::XmlElement> ("Insert");
                    ix->setAttribute ("ref", (int) live->units.size());
                    live->units.push_back (u);
                    ix->setAttribute ("bypassed", u->bypassed.load());
                    ix->setAttribute ("autoGain", u->autoGain.load());
                    ix->setAttribute ("inDb", u->inDb.load()); ix->setAttribute ("outDb", u->outDb.load()); ix->setAttribute ("mix", u->mix.load());
                    for (auto& p : u->params()) ix->setAttribute ("p_" + p.key, p.value->load());
                }
                else ix = host.saveUnit (*u, dir);
                ix->setAttribute ("slot", i);
                parent.addChildElement (ix.release());
            }
    }

    // fills the rack's slots from the session; a slot the session leaves empty is emptied
    inline void restoreInserts (InsertRack& rack, InsertHost& host, const juce::File& dir, const juce::XmlElement& parent, juce::StringArray& warnings, const Live* live = nullptr)
    {
        rack.keyBus = parent.getIntAttribute ("key", -1);   // wired by Console::applyKeys once the buses are there
        std::array<bool, InsertRack::kSlots> listed {};
        for (auto* ix : parent.getChildWithTagNameIterator ("Insert"))
        {
            const int slot = ix->getIntAttribute ("slot");
            if (slot < 0 || slot >= InsertRack::kSlots) continue;
            listed[(size_t) slot] = true;
            if (live != nullptr)
            {
                const int ref = ix->getIntAttribute ("ref", -1);
                if (ref < 0 || ref >= (int) live->units.size()) continue;
                const auto& u = live->units[(size_t) ref];
                if (rack.units()[(size_t) slot] != u) rack.set (slot, u);   // a unit already in place is left running
                u->bypassed = ix->getBoolAttribute ("bypassed");
                u->autoGain = ix->getBoolAttribute ("autoGain");
                u->inDb = (float) ix->getDoubleAttribute ("inDb"); u->outDb = (float) ix->getDoubleAttribute ("outDb");
                u->mix = (float) ix->getDoubleAttribute ("mix", 1.0);
                for (auto& p : u->params())
                    if (ix->hasAttribute ("p_" + p.key)) *p.value = (float) ix->getDoubleAttribute ("p_" + p.key);
                continue;
            }
            const auto w = host.restoreUnit (rack, slot, *ix, dir);
            if (w.isNotEmpty()) warnings.add (w);
        }
        for (int i = 0; i < InsertRack::kSlots; ++i)
            if (! listed[(size_t) i] && rack.units()[(size_t) i] != nullptr) rack.set (i, nullptr);
    }

    template <class T> void writeFader (T& t, juce::XmlElement& parent)
    {
        auto* fx = parent.createNewChildElement ("Fader");
        fx->setAttribute ("db", t.dsp->faderDb.load()); fx->setAttribute ("pan", t.dsp->pan.load()); fx->setAttribute ("mute", t.dsp->mute.load());
        if (t.dsp->solo.load()) fx->setAttribute ("solo", true);
        if (t.dsp->sendsOnly.load()) fx->setAttribute ("sendsOnly", true);
        t.autom->save (parent);   // its automation, if any
    }
    template <class T> void readFader (T& t, const juce::XmlElement& parent)
    {
        if (auto* x = parent.getChildByName ("Fader"))
        {
            t.dsp->faderDb = (float) x->getDoubleAttribute ("db"); t.dsp->pan = (float) x->getDoubleAttribute ("pan");
            t.dsp->mute = x->getBoolAttribute ("mute"); t.dsp->setSolo (x->getBoolAttribute ("solo"));
            t.dsp->sendsOnly = x->getBoolAttribute ("sendsOnly");
        }
        t.autom->load (parent);
    }
    template <class T> void writeSends (T& t, juce::XmlElement& parent)
    {
        auto* snx = parent.createNewChildElement ("Sends");
        for (int k = 0; k < mdaw::SendNode::kSends; ++k)
        {
            snx->setAttribute ("level" + juce::String (k + 1), t.sends->levelDb[(size_t) k].load());
            snx->setAttribute ("pre" + juce::String (k + 1), t.sends->pre[(size_t) k].load());
        }
        if (t.route != 0) snx->setAttribute ("assign", (int) t.route);   // the assign keys (Console::Channel::route)
    }
    template <class T> void readSends (T& t, const juce::XmlElement& parent)
    {
        if (auto* x = parent.getChildByName ("Sends"))
            for (int a = 0; a < mdaw::SendNode::kSends; ++a)
            {
                t.sends->levelDb[(size_t) a] = (float) x->getDoubleAttribute ("level" + juce::String (a + 1), -90.0);
                t.sends->pre[(size_t) a] = x->getBoolAttribute ("pre" + juce::String (a + 1));
            }
        t.route = (uint32_t) (parent.getChildByName ("Sends") != nullptr ? parent.getChildByName ("Sends")->getIntAttribute ("assign", 0) : 0);
    }
    template <class T> void readStrip (T& t, const juce::XmlElement& parent) { if (auto* x = parent.getChildByName ("Strip")) t.strip->visit (Reader { *x }); }

    // the whole session as XML (live: as undo keeps it, see Live)
    inline std::unique_ptr<juce::XmlElement> toXml (Console& c, InsertHost& host, const juce::File& dir, Live* live = nullptr)
    {
        auto rootPtr = std::make_unique<juce::XmlElement> ("ModularDawSession");
        auto& root = *rootPtr;
        auto path = [&] (const juce::File& f) { return live != nullptr ? f.getFullPathName() : portable::stored (f, dir); };
        root.setAttribute ("version", 1);
        if (live == nullptr)
        {
            root.setAttribute ("sampleRate", c.deck.transport.sampleRate.load());
            root.setAttribute ("position", juce::String (c.deck.transport.position.load()));
            root.setAttribute ("reel", portable::stored (c.deck.reelFolder(), dir));
            if (c.bookends.load()) root.setAttribute ("bookends", true);
            if (c.bookendsPush.load() > 0.0f) root.setAttribute ("bookendsPush", (double) c.bookendsPush.load());
            if (c.bookendsWhere.load() != 0) root.setAttribute ("bookendsWhere", c.bookendsWhere.load());
            if (c.u47On.load()) root.setAttribute ("u47", true);
            if (c.radioOn.load()) root.setAttribute ("radio", true);
            if (c.outputDrive.load() != Console::kU47DriveStart) root.setAttribute ("outputDrive", (double) c.outputDrive.load());
            if (c.radioDrive.load() != Console::kRadioDriveStart) root.setAttribute ("radioDrive", (double) c.radioDrive.load());
            if (c.radioAmount.load() != Console::kRadioAmountStart) root.setAttribute ("radioAmount", (double) c.radioAmount.load());
            root.setAttribute ("loopStart", juce::String (c.deck.transport.loopStart.load()));
            root.setAttribute ("loopEnd", juce::String (c.deck.transport.loopEnd.load()));
            root.setAttribute ("loopOn", c.deck.transport.loopOn.load());
            root.setAttribute ("punchIn", juce::String (c.deck.transport.punchIn.load()));
            root.setAttribute ("punchOut", juce::String (c.deck.transport.punchOut.load()));
            root.setAttribute ("punchOn", c.deck.transport.punchOn.load());
        }
        root.setAttribute ("punchPreRoll", c.deck.preRollBars.load());
        root.setAttribute ("punchPostRoll", c.deck.postRollBars.load());
        root.setAttribute ("punchFadeMs", c.deck.punchFadeMs.load());
        root.setAttribute ("bpm", HostPlayHead::get().bpm.load());
        root.setAttribute ("tapeMachine", c.deck.transport.machine.load());
        root.setAttribute ("console", c.model);
        root.setAttribute ("panLaw", c.panLaw.load());
        root.setAttribute ("recordBits", c.deck.recordBits.load());
        if (c.deck.transport.sampleRate.load() > 0) root.setAttribute ("sampleRate", c.deck.transport.sampleRate.load());
        root.setAttribute ("tapeDrive", (double) c.deck.transport.machineDrive.load());
        root.setAttribute ("timeSig", juce::String (HostPlayHead::get().numerator.load()) + "/" + juce::String (HostPlayHead::get().denominator.load()));

        for (auto& s : c.sections)
        {
            auto* sx = root.createNewChildElement ("Section");
            sx->setAttribute ("name", juce::String (s.name));
            if (! s.order.empty()) { juce::StringArray o; for (int k : s.shown()) o.add (juce::String (k)); sx->setAttribute ("order", o.joinIntoString (" ")); }
            for (auto& ch : s.channels)
            {
                auto* cx = sx->createNewChildElement ("Channel");
                if (! ch.label.empty()) cx->setAttribute ("name", juce::String (ch.label));
                if (ch.tape->laneHeight > 0) cx->setAttribute ("laneHeight", ch.tape->laneHeight);
                if (ch.tape->laneColour != 0) cx->setAttribute ("laneColour", juce::Colour (ch.tape->laneColour).toDisplayString (false));
                if (ch.inA != -1) cx->setAttribute ("input", ch.inA);
                if (ch.inB >= 0) cx->setAttribute ("input2", ch.inB);
                if (ch.freeze->frozen()) cx->setAttribute ("frozen", path (ch.freeze->file));
                ch.strip->visit (Writer { *cx->createNewChildElement ("Strip") });
                writeFader (ch, *cx);
                saveInserts (*ch.rack, host, dir, *cx, live);
                writeSends (ch, *cx);
                if (live != nullptr) continue;
                for (auto& t : ch.tape->takes->takes)
                {
                    auto* tx = cx->createNewChildElement ("Take");
                    tx->setAttribute ("file", portable::stored (t->file, dir));
                    tx->setAttribute ("start", juce::String (t->start)); tx->setAttribute ("offset", juce::String (t->offset));
                    tx->setAttribute ("length", juce::String (t->length));
                    tx->setAttribute ("fadeIn", juce::String (t->fadeIn)); tx->setAttribute ("fadeOut", juce::String (t->fadeOut));
                    tx->setAttribute ("muted", t->muted.load());
                    if (t->gain != 1.0f) tx->setAttribute ("gain", (double) t->gain);
                    if (t->fadeInCurve != 0) tx->setAttribute ("fadeInCurve", t->fadeInCurve);
                    if (t->fadeOutCurve != 0) tx->setAttribute ("fadeOutCurve", t->fadeOutCurve);
                }
            }
        }
        for (auto& b : c.buses)
        {
            auto* bx = root.createNewChildElement ("Bus");
            bx->setAttribute ("name", juce::String (b.name));
            b.strip->visit (Writer { *bx->createNewChildElement ("Strip") });
            writeFader (b, *bx);
            saveInserts (*b.rack, host, dir, *bx, live);
            if (b.freeze->frozen()) bx->setAttribute ("frozen", path (b.freeze->file));
        }
        for (auto& t : c.instruments)
        {
            auto* ix = root.createNewChildElement ("Instrument");
            ix->setAttribute ("name", juce::String (t.name));
            ix->setAttribute ("listening", t.src->listening.load());
            if (t.src->midi.laneHeight > 0) ix->setAttribute ("laneHeight", t.src->midi.laneHeight);
            if (t.src->midi.laneColour != 0) ix->setAttribute ("laneColour", juce::Colour (t.src->midi.laneColour).toDisplayString (false));
            if (t.freeze->frozen()) ix->setAttribute ("frozen", path (t.freeze->file));
            if (live == nullptr) for (auto& clip : t.src->midi.list().clips) midixml::save (*clip, *ix);
            if (auto u = t.src->unit())
            {
                if (live != nullptr)
                {
                    ix->createNewChildElement ("Plugin")->setAttribute ("ref", (int) live->units.size());
                    live->units.push_back (u);
                }
                else
                {
                    auto px = host.saveUnit (*u, dir);
                    px->setTagName ("Plugin");
                    ix->addChildElement (px.release());
                }
            }
            else if (t.src->missingPlugin != nullptr && live == nullptr)
                ix->addChildElement (new juce::XmlElement (*t.src->missingPlugin));   // not on this computer: kept as it came
            t.strip->visit (Writer { *ix->createNewChildElement ("Strip") });
            writeFader (t, *ix);
            saveInserts (*t.rack, host, dir, *ix, live);
            writeSends (t, *ix);
        }
        auto* ox = root.createNewChildElement ("Outboard");
        for (auto& u : c.outboard) saveInserts (*u.rack, host, dir, *ox->createNewChildElement ("Unit"), live);
        auto* lx = root.createNewChildElement ("Lunchbox");
        for (auto& u : c.lunchbox) saveInserts (*u.rack, host, dir, *lx->createNewChildElement ("Slot"), live);
        c.busComp->visit (Writer { *root.createNewChildElement ("BusComp") });
        c.ridgeComp->visit (Writer { *root.createNewChildElement ("RidgeComp") });
        c.diodeComp->visit (Writer { *root.createNewChildElement ("DiodeComp") });
        c.fetComp->visit (Writer { *root.createNewChildElement ("FetComp") });
        c.zenerComp->visit (Writer { *root.createNewChildElement ("ZenerComp") });
        c.tubeComp->visit (Writer { *root.createNewChildElement ("TubeComp") });
        c.nineComp->visit (Writer { *root.createNewChildElement ("NineComp") });
        c.safety->visit (Writer { *root.createNewChildElement ("Safety") });
        c.mixdown->visit (Writer { *root.createNewChildElement ("Mixdown") });
        c.click.visit (Writer { *root.createNewChildElement ("Click") });
        {
            auto* mx = root.createNewChildElement ("Master");
            mx->setAttribute ("db", c.master->faderDb.load());
            c.masterAuto->save (*mx);
            saveInserts (*c.masterRack, host, dir, *mx, live);   // the master's plugin
        }
        for (auto& cord : c.bay.cords())
        {
            auto* x = root.createNewChildElement ("Cord");
            x->setAttribute ("from", juce::String (c.jackName (cord.from)));
            x->setAttribute ("to", juce::String (c.jackName (cord.to)));
        }
        return rootPtr;
    }

    inline bool save (Console& c, InsertHost& host, const juce::File& file, juce::String& err)
    {
        const auto dir = file.getParentDirectory();
        dir.createDirectory();
        auto root = toXml (c, host, dir);
        if (! root->writeTo (file)) { err = "Could not write " + file.getFullPathName(); return false; }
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
                    const auto f = portable::find (oldDir, e.getStringAttribute (name));
                    if (! f.isAChildOf (oldDir)) e.setAttribute (name, f.getFullPathName());
                }
            for (auto* child : e.getChildIterator()) fix (*child);
        };
        fix (*xml);
        if (! xml->writeTo (newFile)) { err = "Could not write " + newFile.getFullPathName(); return false; }
        return true;
    }

    // ---- project cleanup and export ----

    inline bool isAudioFile (const juce::File& f) { return f.hasFileExtension ("wav;aif;aiff;flac;w64"); }

    // every saved version of the session in its folder (Session.mdaw and any other .mdaw there), as text: a recording
    // whose name is in one of them is never cleaned up, so opening a saved version always finds its takes
    inline juce::String namedInSavedSessions (Console& c)
    {
        juce::String all;
        const auto dir = c.deck.reelFolder().getParentDirectory();
        for (auto& f : dir.findChildFiles (juce::File::findFiles, false, "*.mdaw")) all << f.loadFileAsString();
        return all;
    }

    // Recordings in the session's reel folder that nothing uses: not a take on the reel, and not one an undo or a redo
    // would bring back. (Frozen renders, bounces and assets are left alone.)
    inline juce::Array<juce::File> unusedRecordings (Console& c)
    {
        juce::Array<juce::File> out;
        const auto reel = c.deck.reelFolder();
        if (! reel.isDirectory()) return out;
        const auto used = c.deck.filesInUse();
        const auto saved = namedInSavedSessions (c);
        for (auto& f : reel.findChildFiles (juce::File::findFiles, false))
            if (isAudioFile (f) && used.count (f.getFullPathName()) == 0 && ! saved.contains (f.getFileName())) out.add (f);
        return out;
    }

    // Recordings that no take on the tracks uses, but that an undo or a redo would bring back (the separate takes
    // after a join, a discarded punch...): Clean Up can take these too at the end of a session, which ends undo and
    // redo for the tape
    inline juce::Array<juce::File> undoOnlyRecordings (Console& c)
    {
        juce::Array<juce::File> out;
        const auto reel = c.deck.reelFolder();
        if (! reel.isDirectory()) return out;
        const auto all = c.deck.filesInUse(), now = c.deck.filesOnTape();
        const auto saved = namedInSavedSessions (c);
        for (auto& f : reel.findChildFiles (juce::File::findFiles, false))
            if (isAudioFile (f) && all.count (f.getFullPathName()) != 0 && now.count (f.getFullPathName()) == 0 && ! saved.contains (f.getFileName())) out.add (f);
        return out;
    }

    // Export: the whole project into a new folder that stands on its own. Only what the session uses is copied: the
    // takes on the reel (also ones dropped in from other folders, which go in "Imported"), frozen renders, and the NAM
    // and IR files, plus the bounces if asked. Unused recordings stay behind. The session keeps working where it is.
    inline bool exportProject (Console& c, InsertHost& host, const juce::File& newDir, bool withBounces, juce::String& err, int& copied)
    {
        copied = 0;
        const auto oldDir = folderFor (c);
        if (newDir == oldDir || newDir.isAChildOf (oldDir)) { err = "Choose a folder outside the current session's folder."; return false; }
        if (newDir.isDirectory() && newDir.getNumberOfChildFiles (juce::File::findFilesAndDirectories) > 0)
        { err = newDir.getFullPathName() + " is not empty: choose a new name."; return false; }
        const auto tmp = oldDir.getChildFile ("Export (temporary).mdaw");
        if (! save (c, host, tmp, err)) return false;
        auto xml = juce::XmlDocument::parse (tmp);
        tmp.deleteFile();
        if (xml == nullptr) { err = "Could not read the session back."; return false; }
        if (! newDir.createDirectory()) { err = "Could not make " + newDir.getFullPathName(); return false; }

        std::map<juce::String, juce::String> done;   // each file copied once, however many takes use it
        bool ok = true;
        std::function<void (juce::XmlElement&)> collect = [&] (juce::XmlElement& e)
        {
            for (auto* name : { "file", "frozen" })
                if (e.hasAttribute (name) && ok)
                {
                    const auto from = portable::find (oldDir, e.getStringAttribute (name));
                    if (! from.existsAsFile()) continue;   // already missing: the session says so when it opens
                    auto it = done.find (from.getFullPathName());
                    if (it == done.end())
                    {
                        const auto to = from.isAChildOf (oldDir) ? newDir.getChildFile (from.getRelativePathFrom (oldDir))
                                                                 : newDir.getChildFile ("Imported").getNonexistentChildFile (from.getFileNameWithoutExtension(), from.getFileExtension(), false);
                        to.getParentDirectory().createDirectory();
                        if (! from.copyFileTo (to)) { err = "Could not copy " + from.getFullPathName() + " (is the disk full?)"; ok = false; return; }
                        ++copied;
                        it = done.emplace (from.getFullPathName(), to.getRelativePathFrom (newDir).replaceCharacter ('\\', '/')).first;
                    }
                    e.setAttribute (name, it->second);
                }
            for (auto* child : e.getChildIterator()) collect (*child);
        };
        collect (*xml);
        if (! ok) return false;
        // the reel folder itself, even if empty, so new recordings have their place
        newDir.getChildFile (c.deck.reelFolder().getFileName()).createDirectory();
        if (withBounces)
            if (const auto b = oldDir.getChildFile ("Bounces"); b.isDirectory())
                if (! b.copyDirectoryTo (newDir.getChildFile ("Bounces"))) { err = "Could not copy the bounces (is the disk full?)"; return false; }
        if (! xml->writeTo (newDir.getChildFile (kFileName))) { err = "Could not write the session in " + newDir.getFullPathName(); return false; }
        return true;
    }

    // ---- a whole session in one file (.mdawpack, Umberto, December 26): the exported folder (exportProject) zipped,
    // with the paths inside it relative, so it opens on any computer. Sessions still save in their own folder in
    // Documents as always; the pack is only a copy to carry.
    inline const char* kPackExtension = ".mdawpack";

    inline bool pack (const juce::File& folder, const juce::File& out, juce::String& err)
    {
        juce::ZipFile::Builder zip;
        for (auto& f : folder.findChildFiles (juce::File::findFiles, true))
            zip.addFile (f, isAudioFile (f) ? 1 : 6, folder.getFileName() + "/" + f.getRelativePathFrom (folder).replaceCharacter ('\\', '/'));
        out.deleteFile();
        juce::FileOutputStream os (out);
        if (! os.openedOk()) { err = "Could not write " + out.getFullPathName(); return false; }
        double progress = 0;
        if (! zip.writeToStream (os, &progress)) { err = "Could not write " + out.getFullPathName() + " (is the disk full?)"; return false; }
        return true;
    }

    // unpacks a .mdawpack into a new folder under parent; returns the session file in it (or an empty File and err)
    inline juce::File unpack (const juce::File& packFile, const juce::File& parent, juce::String& err)
    {
        juce::ZipFile zip (packFile);
        if (zip.getNumEntries() == 0) { err = packFile.getFileName() + " is not a session pack."; return {}; }
        const auto dir = parent.getNonexistentChildFile (packFile.getFileNameWithoutExtension(), {}, true);
        const auto tmp = dir.getSiblingFile (dir.getFileName() + " unpacking");
        tmp.deleteRecursively();
        if (const auto r = zip.uncompressTo (tmp, false); r.failed()) { tmp.deleteRecursively(); err = r.getErrorMessage(); return {}; }
        // the pack holds one top folder: that becomes the session's folder
        auto inner = tmp;
        if (const auto kids = tmp.findChildFiles (juce::File::findDirectories, false); kids.size() == 1
            && tmp.findChildFiles (juce::File::findFiles, false).isEmpty()) inner = kids[0];
        if (! inner.getChildFile (kFileName).existsAsFile()) { tmp.deleteRecursively(); err = packFile.getFileName() + " has no session in it."; return {}; }
        if (! inner.moveFileTo (dir)) { tmp.deleteRecursively(); err = "Could not unpack into " + dir.getFullPathName(); return {}; }
        tmp.deleteRecursively();
        return dir.getChildFile (kFileName);
    }

    // Puts a session's console in place. build: from scratch (the caller has stopped the tape and closed the plugin
    // windows); otherwise onto the console as it stands, which must have the same tracks, buses and units (undo of a
    // mixer move). live: an undo step (Live), so takes and clips are left to the deck.
    inline void fromXml (Console& c, InsertHost& host, const juce::XmlElement& root, const juce::File& dir, juce::StringArray& warnings,
                         const Live* live = nullptr, bool build = true)
    {
        if (build)
        {
            c.clear();
            if (live != nullptr) { c.commit(); c.deck.waitForAudio(); }   // the old racks are off the audio thread before their units move
        }
        HostPlayHead::get().bpm = root.getDoubleAttribute ("bpm", 120.0);
        if (live == nullptr)
        {
            c.bookends = MDAW_EDITION == 1 && root.getBoolAttribute ("bookends", false);   // a song saved before has none: off
            c.bookendsPush = MDAW_EDITION == 1 ? juce::jlimit (0.0f, mdaw::bookends::kMaxPush, (float) root.getDoubleAttribute ("bookendsPush", 0.0)) : 0.0f;
            c.bookendsWhere = MDAW_EDITION == 1 ? juce::jlimit (0, 1, root.getIntAttribute ("bookendsWhere", 0)) : 0;
            c.u47On = MDAW_EDITION == 1 && root.getBoolAttribute ("u47", false);
            c.radioOn = MDAW_EDITION == 1 && root.getBoolAttribute ("radio", false);
            c.outputDrive = juce::jlimit (0.0f, Console::kOutputDriveMax, (float) root.getDoubleAttribute ("outputDrive", Console::kU47DriveStart));
            c.radioDrive = juce::jlimit (0.0f, Console::kRadioDriveMax, (float) root.getDoubleAttribute ("radioDrive", Console::kRadioDriveStart));
            c.radioAmount = juce::jlimit (0.0f, 1.0f, (float) root.getDoubleAttribute ("radioAmount", Console::kRadioAmountStart));
        }
        c.deck.transport.machine = juce::jlimit (0, (int) tape::models().size() - 1, root.getIntAttribute ("tapeMachine", 0));
        c.setModel (root.getIntAttribute ("console", Console::kDefaultModel));
        c.panLaw = juce::jlimit (0, mdaw::PlainChannel::kPanLaws - 1, root.getIntAttribute ("panLaw", 0));
        {
            const int bits = root.getIntAttribute ("recordBits", 32);
            c.deck.recordBits = bits == 16 || bits == 24 ? bits : 32;
            c.deck.sessionSampleRate = root.getDoubleAttribute ("sampleRate", 0.0);
        }
        c.deck.transport.machineDrive = (float) root.getDoubleAttribute ("tapeDrive", 0.0);
        {
            const auto sig = root.getStringAttribute ("timeSig", "4/4");
            HostPlayHead::get().numerator = std::max (1, sig.upToFirstOccurrenceOf ("/", false, false).getIntValue());
            HostPlayHead::get().denominator = std::max (1, sig.fromFirstOccurrenceOf ("/", false, false).getIntValue());
        }

        std::vector<std::pair<Console::FreezeRef, juce::File>> frozen;   // applied once every track is in
        int channelIndex = 0, sectionIndex = 0;
        for (auto* sx : root.getChildWithTagNameIterator ("Section"))
        {
            int count = 0;
            for (auto* x : sx->getChildWithTagNameIterator ("Channel")) { (void) x; ++count; }
            if (count == 0) continue;
            if (build) { if (! c.addSection (sx->getStringAttribute ("name").toStdString(), count)) continue; }
            else if (sectionIndex >= (int) c.sections.size()) break;
            auto& sec = build ? c.sections.back() : c.sections[(size_t) sectionIndex];
            ++sectionIndex;
            sec.name = sx->getStringAttribute ("name").toStdString();
            sec.order.clear();
            for (auto& t : juce::StringArray::fromTokens (sx->getStringAttribute ("order"), " ", "")) if (t.isNotEmpty()) sec.order.push_back (t.getIntValue());
            int k = 0;
            for (auto* cx : sx->getChildWithTagNameIterator ("Channel"))
            {
                if (k >= (int) sec.channels.size()) break;
                auto& ch = sec.channels[(size_t) k++];
                ch.label = cx->getStringAttribute ("name").toStdString();
                ch.tape->laneHeight = cx->getIntAttribute ("laneHeight");
                ch.tape->laneColour = cx->hasAttribute ("laneColour") ? (0xff000000u | (juce::uint32) cx->getStringAttribute ("laneColour").getHexValue32()) : 0u;
                ch.inA = cx->getIntAttribute ("input", -1);
                ch.inB = cx->getIntAttribute ("input2", -1);
                c.wireInput (ch, channelIndex);
                if (build && cx->hasAttribute ("frozen")) frozen.push_back ({ { Console::FreezeRef::channel, channelIndex }, portable::find (dir, cx->getStringAttribute ("frozen")) });
                ++channelIndex;
                readStrip (ch, *cx);
                readFader (ch, *cx);
                host.loadingWhere = ch.label.empty() ? juce::String ("a track") : juce::String (ch.label);
                restoreInserts (*ch.rack, host, dir, *cx, warnings, live);
                readSends (ch, *cx);
                if (live != nullptr) continue;
                auto list = std::make_shared<TakeList>();
                for (auto* tx : cx->getChildWithTagNameIterator ("Take"))
                {
                    const auto f = portable::find (dir, tx->getStringAttribute ("file"));
                    auto t = c.deck.restoreTake (f, tx->getStringAttribute ("start").getLargeIntValue(), tx->getStringAttribute ("offset").getLargeIntValue(),
                                                 tx->getStringAttribute ("length").getLargeIntValue(), tx->getStringAttribute ("fadeIn").getLargeIntValue(),
                                                 tx->getStringAttribute ("fadeOut").getLargeIntValue(), tx->getBoolAttribute ("muted"));
                    if (t != nullptr)
                    {
                        t->gain = (float) tx->getDoubleAttribute ("gain", 1.0);
                        t->fadeInCurve = std::clamp (tx->getIntAttribute ("fadeInCurve"), 0, Take::kCurves - 1);
                        t->fadeOutCurve = std::clamp (tx->getIntAttribute ("fadeOutCurve"), 0, Take::kCurves - 1);
                        list->takes.push_back (t);
                    }
                    else warnings.add (f.getFileName() + ": take not found");
                }
                ch.tape->publish (list);
            }
        }
        if (build && c.sections.empty()) c.addSection ("Tracks", 8);

        int busIndex = 0;
        for (auto* bx : root.getChildWithTagNameIterator ("Bus"))
        {
            if (build) { if (! c.addBus (bx->getStringAttribute ("name").toStdString())) break; }
            else if (busIndex >= (int) c.buses.size()) break;
            const int bi = build ? (int) c.buses.size() - 1 : busIndex;
            ++busIndex;
            auto& b = c.buses[(size_t) bi];
            b.name = bx->getStringAttribute ("name").toStdString();
            readStrip (b, *bx);
            readFader (b, *bx);
            host.loadingWhere = juce::String (b.name);
            restoreInserts (*b.rack, host, dir, *bx, warnings, live);
            if (build && bx->hasAttribute ("frozen"))
            {
                const auto f = portable::find (dir, bx->getStringAttribute ("frozen"));
                if (! BusRender::freeze (c, bi, f)) warnings.add (f.getFileName() + ": frozen render not found, the bus plays live");
            }
        }

        int instIndex = 0;
        for (auto* ix : root.getChildWithTagNameIterator ("Instrument"))
        {
            if (build) { if (! c.addInstrument (ix->getStringAttribute ("name").toStdString())) break; }
            else if (instIndex >= (int) c.instruments.size()) break;
            const int ti = build ? (int) c.instruments.size() - 1 : instIndex;
            ++instIndex;
            auto& t = c.instruments[(size_t) ti];
            t.name = ix->getStringAttribute ("name").toStdString();
            t.src->listening = ix->getBoolAttribute ("listening", true);
            t.src->midi.laneHeight = ix->getIntAttribute ("laneHeight");
            t.src->midi.laneColour = ix->hasAttribute ("laneColour") ? (0xff000000u | (juce::uint32) ix->getStringAttribute ("laneColour").getHexValue32()) : 0u;
            if (build && ix->hasAttribute ("frozen"))
                frozen.push_back ({ { Console::FreezeRef::instrument, ti }, portable::find (dir, ix->getStringAttribute ("frozen")) });
            if (live == nullptr)
            {
                auto clips = std::make_shared<ClipList>();
                for (auto* cx : ix->getChildWithTagNameIterator ("Clip")) clips->clips.push_back (midixml::load (*cx));
                t.src->midi.publish (clips);
            }
            if (auto* px = ix->getChildByName ("Plugin"))
            {
                if (live != nullptr)
                {
                    const int ref = px->getIntAttribute ("ref", -1);
                    if (ref >= 0 && ref < (int) live->units.size())
                        if (auto u = std::dynamic_pointer_cast<Vst3Unit> (live->units[(size_t) ref]); u != t.src->unit()) t.src->setUnit (u);
                }
                else
                {
                    juce::String e;
                    host.loadingWhere = juce::String (t.name);
                    if (auto u = host.makeVst3 (*px, t.src->sampleRate(), t.src->blockSize(), e)) { t.src->setUnit (u); t.src->missingPlugin.reset(); }
                    else
                    {
                        warnings.add (e);
                        t.src->missingPlugin = std::make_shared<juce::XmlElement> (*px);
                        juce::String name, maker, cat;
                        if (auto* d = px->getChildByName ("PLUGIN")) { name = d->getStringAttribute ("name"); maker = d->getStringAttribute ("manufacturer"); cat = d->getStringAttribute ("category"); }
                        host.noteMissing (name, maker, cat, true);
                    }
                }
            }
            else if (t.src->unit() != nullptr) t.src->setUnit (nullptr);
            readStrip (t, *ix);
            readFader (t, *ix);
            if (live == nullptr && t.src->unit() == nullptr && t.src->missingPlugin != nullptr) t.dsp->mute = true;   // its instrument is missing
            host.loadingWhere = juce::String (t.name);
            restoreInserts (*t.rack, host, dir, *ix, warnings, live);
            readSends (t, *ix);
        }
        if (auto* ox = root.getChildByName ("Outboard"))
        {
            int u = 0;
            for (auto* ux : ox->getChildWithTagNameIterator ("Unit"))
            {
                if (build) { if (! c.addOutboard()) break; }
                else if (u >= (int) c.outboard.size()) break;
                host.loadingWhere = "the outboard rack";
                restoreInserts (*c.outboard[(size_t) (build ? (int) c.outboard.size() - 1 : u)].rack, host, dir, *ux, warnings, live);
                ++u;
            }
        }
        {
            // the lunchbox's ten slots are always there; a session from before it had one leaves them empty
            const juce::XmlElement empty ("Slot");
            std::vector<const juce::XmlElement*> slots;
            if (auto* lx = root.getChildByName ("Lunchbox")) for (auto* sx : lx->getChildWithTagNameIterator ("Slot")) slots.push_back (sx);
            host.loadingWhere = "the 500 lunchbox";
            for (size_t k = 0; k < c.lunchbox.size(); ++k)
                restoreInserts (*c.lunchbox[k].rack, host, dir, k < slots.size() ? *slots[k] : empty, warnings, live);
        }
        if (auto* x = root.getChildByName ("BusComp")) c.busComp->visit (Reader { *x });
        if (auto* x = root.getChildByName ("RidgeComp")) c.ridgeComp->visit (Reader { *x });
        {
            // a session from before the diode compressor had none: it starts out, as it was then
            mdaw::DiodeBusComp fresh;
            c.diodeComp->in = false; c.diodeComp->type = fresh.type.load(); c.diodeComp->threshDb = fresh.threshDb.load();
            c.diodeComp->ratio = fresh.ratio.load(); c.diodeComp->recovery = fresh.recovery.load();
            c.diodeComp->limitDb = fresh.limitDb.load(); c.diodeComp->makeupDb = fresh.makeupDb.load();
            if (auto* x = root.getChildByName ("DiodeComp")) c.diodeComp->visit (Reader { *x });
            mdaw::FetBusComp f;
            auto& e = *c.fetComp;
            e.in = false; e.threshDb = f.threshDb.load(); e.ratio = f.ratio.load(); e.attack = f.attack.load();
            e.release = f.release.load(); e.makeupDb = f.makeupDb.load(); e.couple = f.couple.load(); e.mix = f.mix.load();
            if (auto* x = root.getChildByName ("FetComp")) c.fetComp->visit (Reader { *x });
            mdaw::ZenerBusComp z;
            auto& zc = *c.zenerComp;
            zc.in = false; zc.limit = z.limit.load(); zc.driveDb = z.driveDb.load(); zc.recovery = z.recovery.load(); zc.outputDb = z.outputDb.load();
            if (auto* x = root.getChildByName ("ZenerComp")) c.zenerComp->visit (Reader { *x });
        }
        c.tubeComp->setDefaults();   // songs from before the tube desk have none: it stays out
        if (auto* x = root.getChildByName ("TubeComp")) c.tubeComp->visit (Reader { *x });
        c.nineComp->setDefaults();   // the same for the wide-band desk's
        if (auto* x = root.getChildByName ("NineComp")) c.nineComp->visit (Reader { *x });
        c.safety->setDefaults();   // on in every song, older ones too: below the ceiling it changes nothing
        if (auto* x = root.getChildByName ("Safety")) c.safety->visit (Reader { *x });
        c.mixdown->setDefaults();   // older songs: no mixdown tape
        if (auto* x = root.getChildByName ("Mixdown")) c.mixdown->visit (Reader { *x });
        if (auto* x = root.getChildByName ("Click")) c.click.visit (Reader { *x });
        if (auto* x = root.getChildByName ("Master"))
        {
            c.master->faderDb = (float) x->getDoubleAttribute ("db");
            c.masterAuto->load (*x);
            host.loadingWhere = "the master";
            restoreInserts (*c.masterRack, host, dir, *x, warnings, live);
        }

        std::vector<mdaw::Cord> cords;
        for (auto* x : root.getChildWithTagNameIterator ("Cord"))
        {
            mdaw::Jack from, to;
            if (c.jackFromName (x->getStringAttribute ("from").toStdString(), true, from) && c.jackFromName (x->getStringAttribute ("to").toStdString(), false, to))
                cords.push_back ({ from, to });
        }
        auto same = [] (const std::vector<mdaw::Cord>& a, const std::vector<mdaw::Cord>& b)
        {
            if (a.size() != b.size()) return false;
            for (size_t i = 0; i < a.size(); ++i)
                if (! (a[i].from == b[i].from && a[i].to == b[i].to)) return false;
            return true;
        };
        if (! same (cords, c.bay.cords()))
        {
            for (auto cord : c.bay.cords()) c.bay.unpatch (cord.from, cord.to);
            for (auto& cord : cords) c.bay.patch (cord);
        }

        c.applyKeys();      // the keys (sidechains), now that every bus is there
        c.rewireRoutes();    // the sends and the assign keys, now that every bus is there
        c.refreshNames();   // channel names from the reel
        for (auto& [ref, f] : frozen)
            if (! FreezeRender::freeze (c, ref, f)) warnings.add (f.getFileName() + ": frozen render not found, the track plays live");
    }

    // rebuilds the console from a session; problems that did not stop the load (a missing plugin or file) go in warnings
    inline bool load (Console& c, InsertHost& host, const juce::File& file, juce::String& err, juce::StringArray& warnings)
    {
        auto root = juce::XmlDocument::parse (file);
        if (root == nullptr || ! root->hasTagName ("ModularDawSession")) { err = file.getFileName() + " is not a session."; return false; }
        const auto dir = file.getParentDirectory();

        c.deck.stop();
        host.closeAll();
        host.missing.clear();
        fromXml (c, host, *root, dir, warnings);
        host.loadingWhere.clear();
        c.deck.transport.loopOn = false;
        c.deck.transport.loopEnd = std::max<int64_t> (0, root->getStringAttribute ("loopEnd").getLargeIntValue());
        c.deck.transport.loopStart = std::clamp<int64_t> (root->getStringAttribute ("loopStart").getLargeIntValue(), 0, c.deck.transport.loopEnd.load());
        c.deck.transport.loopOn = root->getBoolAttribute ("loopOn") && c.deck.transport.hasArea();
        c.deck.transport.punchOn = false;
        c.deck.transport.punchOut = std::max<int64_t> (0, root->getStringAttribute ("punchOut").getLargeIntValue());
        c.deck.transport.punchIn = std::clamp<int64_t> (root->getStringAttribute ("punchIn").getLargeIntValue(), 0, c.deck.transport.punchOut.load());
        c.deck.transport.punchOn = root->getBoolAttribute ("punchOn") && c.deck.transport.hasPunch();
        c.deck.preRollBars = std::clamp (root->getIntAttribute ("punchPreRoll", 2), 0, 8);
        c.deck.postRollBars = std::clamp (root->getIntAttribute ("punchPostRoll", 1), -1, 8);
        c.deck.punchFadeMs = std::clamp (root->getDoubleAttribute ("punchFadeMs", 10.0), 1.0, 100.0);
        c.deck.setFolder (portable::find (dir, root->getStringAttribute ("reel", "Reel 1")));
        c.deck.locate (root->getStringAttribute ("position").getLargeIntValue());
        c.deck.clearHistory();   // opening a session is not a step to undo
        const double savedRate = root->getDoubleAttribute ("sampleRate");
        if (savedRate > 0 && std::abs (savedRate - c.deck.transport.sampleRate.load()) > 1.0)
            warnings.add ("The session was recorded at " + juce::String (savedRate / 1000.0, 1) + " kHz and the interface runs at "
                          + juce::String (c.deck.transport.sampleRate.load() / 1000.0, 1) + " kHz: set Audio settings to match, or the tape plays at the wrong speed.");
        return true;
    }

    // what must match for an undo step to go back onto the console in place: the same tracks, buses, units and freezes
    inline juce::String shapeOf (const juce::XmlElement& root, const Live& live)
    {
        juce::String s;
        std::function<void (const juce::XmlElement&)> walk = [&] (const juce::XmlElement& e)
        {
            const auto tag = e.getTagName();
            if (tag == "Section" || tag == "Channel" || tag == "Bus" || tag == "Instrument" || tag == "Unit" || tag == "Slot" || tag == "Insert" || tag == "Plugin")
            {
                s << tag << "(";
                if (e.hasAttribute ("slot")) s << e.getStringAttribute ("slot") << ":";
                if (const int ref = e.getIntAttribute ("ref", -1); ref >= 0 && ref < (int) live.units.size()) s << juce::String::toHexString ((juce::pointer_sized_int) live.units[(size_t) ref].get());
                s << e.getStringAttribute ("frozen") << ")";
            }
            for (auto* c : e.getChildIterator()) walk (*c);
        };
        s << "console" << root.getIntAttribute ("console", Console::kDefaultModel) << ";";   // another console: the strips are drawn anew
        walk (root);
        return s;
    }
}
