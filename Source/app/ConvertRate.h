#pragma once

// Convert session (Umberto, December 25): the whole project at another sample rate (44.1, 48, 88.2 or 96 kHz), as a
// copy in a new folder; the old one is left as it was. Every recording the reel uses is resampled (AudioImport.h, a
// windowed-sinc converter) into the new folder's reel, and everything measured in samples moves with it: where each
// take starts, its trims and fades, the loop, the punch points and the playhead. MIDI, tempo, automation (in seconds)
// and every setting stay as they are. Frozen tracks play live again (their renders were at the old rate); they can
// be frozen again. Run prepare() on the message thread, then run() anywhere (it only reads and writes files).
#include "Session.h"
#include "AudioImport.h"

namespace convertrate
{
    struct Job
    {
        std::unique_ptr<juce::XmlElement> xml;   // the session as it stands, paths relative to oldDir
        juce::File oldDir, newDir, newFile;
        double oldRate = 48000.0, newRate = 48000.0;
        int bits = 24;
        juce::String problem;
        juce::StringArray notes;
    };

    inline std::unique_ptr<Job> prepare (Console& c, InsertHost& host, const juce::File& newFile, double newRate, juce::String& err)
    {
        auto j = std::make_unique<Job>();
        j->oldDir = session::folderFor (c);
        j->newDir = newFile.getParentDirectory();
        j->newFile = newFile;
        j->oldRate = c.deck.transport.sampleRate.load();
        j->newRate = newRate;
        j->bits = c.deck.recordBits.load() == 16 ? 16 : c.deck.recordBits.load() == 24 ? 24 : 32;   // as the session records
        if (j->oldRate <= 0) { err = "The session's sample rate is not known yet."; return {}; }
        if (j->newDir == j->oldDir || j->newDir.isAChildOf (j->oldDir)) { err = "Choose a folder outside the current session's folder."; return {}; }
        if (j->newDir.isDirectory() && j->newDir.getNumberOfChildFiles (juce::File::findFilesAndDirectories) > 0)
        { err = j->newDir.getFullPathName() + " is not empty: choose a new name."; return {}; }
        j->xml = session::toXml (c, host, j->oldDir);
        return j;
    }

    inline juce::String rateName (double r) { return juce::String (r / 1000.0, std::fmod (r, 1000.0) == 0 ? 0 : 1) + " kHz"; }

    // progress 0..1; returns false to stop
    inline bool run (Job& j, const std::function<bool (double)>& progress = {})
    {
        auto& root = *j.xml;
        const double k = j.newRate / j.oldRate;
        auto scale = [k] (juce::XmlElement& e, const char* name)
        {
            if (e.hasAttribute (name)) e.setAttribute (name, juce::String ((juce::int64) std::llround ((double) e.getStringAttribute (name).getLargeIntValue() * k)));
        };
        if (! j.newDir.createDirectory()) { j.problem = "Could not make " + j.newDir.getFullPathName(); return false; }

        // the reel: the same place inside the new folder (or a "Reel 1" there if it was elsewhere)
        const auto oldReel = portable::find (j.oldDir, root.getStringAttribute ("reel"));
        const auto newReel = oldReel.isAChildOf (j.oldDir) ? j.newDir.getChildFile (oldReel.getRelativePathFrom (j.oldDir)) : j.newDir.getChildFile ("Reel 1");
        newReel.createDirectory();

        // everything else in the old folder comes along as it is (bounces, NAM and IR files), but not the old reel
        // or the old session; nor the desks' list, as their sessions are not converted
        for (auto& f : j.oldDir.findChildFiles (juce::File::findFilesAndDirectories, false))
        {
            if (f.hasFileExtension ("mdaw") || f == oldReel || f.getFileName() == "Desks.xml") continue;
            const auto to = j.newDir.getChildFile (f.getFileName());
            if (! (f.isDirectory() ? f.copyDirectoryTo (to) : f.copyFileTo (to))) { j.problem = "Could not copy " + f.getFullPathName() + " (is the disk full?)"; return false; }
        }

        // every take, in one list, so progress can count them
        std::vector<juce::XmlElement*> takes;
        std::function<void (juce::XmlElement&)> walk = [&] (juce::XmlElement& e)
        {
            if (e.hasTagName ("Take")) takes.push_back (&e);
            if (e.hasAttribute ("frozen")) { e.removeAttribute ("frozen"); }
            for (auto* ch : e.getChildIterator()) walk (*ch);
        };
        walk (root);
        std::map<juce::String, std::pair<juce::File, juce::int64>> done;   // old file -> new file, its length
        for (size_t i = 0; i < takes.size(); ++i)
        {
            auto& t = *takes[i];
            const auto src = portable::find (j.oldDir, t.getStringAttribute ("file"));
            auto it = done.find (src.getFullPathName());
            if (it == done.end())
            {
                const auto r = audioimport::convert (src, newReel, j.newRate, j.bits, [&] (double p)
                {
                    return ! progress || progress (((double) i + p) / (double) std::max<size_t> (1, takes.size()));
                });
                if (r.problem == "cancelled") { j.problem = "cancelled"; return false; }
                if (r.problem.isNotEmpty()) { j.notes.add (r.problem); continue; }
                it = done.insert ({ src.getFullPathName(), { r.file, r.length } }).first;
            }
            t.setAttribute ("file", portable::stored (it->second.first, j.newDir));
            for (auto* n : { "start", "offset", "length", "fadeIn", "fadeOut" }) scale (t, n);
            // never past the end of the converted file
            const auto off = t.getStringAttribute ("offset").getLargeIntValue(), len = t.getStringAttribute ("length").getLargeIntValue();
            if (off + len > it->second.second) t.setAttribute ("length", juce::String (std::max<juce::int64> (0, it->second.second - off)));
        }
        for (auto* n : { "position", "loopStart", "loopEnd", "punchIn", "punchOut" }) scale (root, n);
        root.setAttribute ("sampleRate", j.newRate);
        root.setAttribute ("reel", portable::stored (newReel, j.newDir));
        if (! root.writeTo (j.newFile)) { j.problem = "Could not write " + j.newFile.getFullPathName(); return false; }
        if (progress) progress (1.0);
        return true;
    }
}
