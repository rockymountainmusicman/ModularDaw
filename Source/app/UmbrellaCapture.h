#pragma once

// TheUmbrella, part 2: making a capture's recording.
//   Chain        a plugin chain of its own (VST3, NAM, IR, The Workshop...), loaded from the usual slot menu or copied
//                from a track, and run offline on the test signal. The console never hears it.
//   DevicePass   takes over the interface: sends the test signal out of one output to real gear and records what comes
//                back on one input, or on several mics at once; or plays the finished capture against the original. The console is silent meanwhile.
//   Package      a capture's folder: the recording, what was captured and how, and the trained .nam once it is there
//   score        how close a trained .nam is to the recording
#include "UmbrellaIr.h"
#include "UmbrellaGuitar.h"
#include "UmbrellaTrainer.h"

namespace umbrella
{
    // ------------------------------------------------------------------------------------------------ the plugin chain
    class Chain
    {
    public:
        static constexpr int kRacks = 3, kSlots = kRacks * InsertRack::kSlots, kBlock = 512;

        Chain() { for (auto& r : racks) { r = std::make_unique<InsertRack>(); r->prepare (kRate, kBlock); } }

        InsertRack& rackOf (int slot) { return *racks[(size_t) (slot / InsertRack::kSlots)]; }
        static int within (int slot) { return slot % InsertRack::kSlots; }
        std::shared_ptr<InsertUnit> unit (int slot) const { return racks[(size_t) (slot / InsertRack::kSlots)]->units()[(size_t) within (slot)]; }
        bool empty() const { for (auto& r : racks) if (! r->empty()) return false; return true; }
        void collect() { for (auto& r : racks) r->collect(); }

        juce::StringArray names() const
        {
            juce::StringArray v;
            for (int s = 0; s < kSlots; ++s) if (auto u = unit (s); u != nullptr && ! u->bypassed.load()) v.add (u->name());
            return v;
        }

        // copies a track's inserts, with their settings, into the free slots from the top. Returns what couldn't be copied.
        juce::String copyFrom (InsertHost& host, const InsertRack& source)
        {
            juce::StringArray problems;
            for (auto& u : source.units())
            {
                if (u == nullptr) continue;
                int free = 0;
                while (free < kSlots && unit (free) != nullptr) ++free;
                if (free == kSlots) { problems.add ("The chain is full."); break; }
                const auto x = host.saveUnit (*u, {});
                const auto err = host.restoreUnit (rackOf (free), within (free), *x, {});
                if (err.isNotEmpty()) problems.add (err);
            }
            return problems.joinIntoString ("\n");
        }

        // message thread, before render(): every unit starts from silence, told it is an offline render
        void begin()
        {
            offline (true);
            // a rack takes a newly loaded unit over as it processes, which nothing has made it do until now
            std::vector<float> l (kBlock, 0.0f), r (kBlock, 0.0f), none (kBlock, 0.0f);
            for (auto& rack : racks)
            {
                for (int i = 0; i < 3; ++i)
                {
                    mdaw::StereoBuf in[2] { { none.data(), none.data() }, { none.data(), none.data() } }, o { l.data(), r.data() };
                    rack->process (in, &o, kBlock);
                    rack->collect();
                }
                rack->prepare (kRate, kBlock);
            }
        }
        void end() { offline (false); for (auto& r : racks) r->prepare (kRate, kBlock); }

        // any thread, between begin() and end(). The result runs on a second past the signal. False: cancelled.
        bool render (const Mono& signal, Mono& out, bool& stereo, const std::function<bool (double)>& progress = {})
        {
            const size_t warm = at (1.0), total = warm + signal.size() + at (1.5);   // a second of silence first, for plugins that settle
            std::vector<float> l (kBlock), r (kBlock), l2 (kBlock), r2 (kBlock), none (kBlock, 0.0f);
            Mono left (total - warm), right (total - warm);
            for (size_t p = 0; p < total; p += kBlock)
            {
                const int n = (int) std::min<size_t> (kBlock, total - p);
                for (int i = 0; i < n; ++i)
                {
                    const size_t s = p + (size_t) i;
                    l[(size_t) i] = r[(size_t) i] = s >= warm && s - warm < signal.size() ? signal[s - warm] : 0.0f;
                }
                for (auto& rack : racks)
                {
                    mdaw::StereoBuf in[2] { { l.data(), r.data() }, { none.data(), none.data() } }, o { l2.data(), r2.data() };
                    rack->process (in, &o, n);
                    std::swap (l, l2); std::swap (r, r2);
                }
                for (int i = 0; i < n; ++i)
                    if (const size_t s = p + (size_t) i; s >= warm)
                    {
                        left[s - warm] = std::isfinite (l[(size_t) i]) ? l[(size_t) i] : 0.0f;
                        right[s - warm] = std::isfinite (r[(size_t) i]) ? r[(size_t) i] : 0.0f;
                    }
                if (progress && (p / kBlock) % 64 == 0 && ! progress ((double) p / (double) total)) return false;
            }
            // a NAM is mono: both sides are the same after most amps; if not, the louder one is captured
            stereo = errorRatio (left, 0, right, 0, left.size()) > 0.0001;
            out = rmsOf (right) > rmsOf (left) * 1.01 ? std::move (right) : std::move (left);
            return true;
        }

    private:
        std::array<std::unique_ptr<InsertRack>, kRacks> racks;
        void offline (bool on)
        {
            for (int s = 0; s < kSlots; ++s) if (auto* v = dynamic_cast<Vst3Unit*> (unit (s).get())) v->plugin->setNonRealtime (on);
        }
    };

    // ---------------------------------------------------------------------------------------------------- the interface
    class DevicePass
    {
    public:
        // ---- message thread ----
        // sends `signal` (at 48 kHz) at a level, and records for a second and a half longer
        void record (const Mono& signal, double deviceRate, int outChannel, const std::vector<int>& inChannels, float sendDb)
        {
            stop();
            rate = deviceRate;
            a = resample (signal, kRate, rate);
            b.clear();
            const float g = std::pow (10.0f, sendDb / 20.0f);
            for (auto& x : a) x *= g;
            length = a.size() + (size_t) (1.5 * rate);
            in = inChannels;
            got.assign (in.size(), Mono (length, 0.0f));
            out = outChannel; out2 = -1;
            const auto far = elsewhere ? elsewhere (outChannel) : Elsewhere {};
            split = far.on; rolling = far.rolling;
            lead = (long long) (0.25 * rate); early = (long long) (0.01 * rate);
            origin = kNoTime; sent = heard = kNoTime; broken = false;
            begin (recording);
        }

        // In a plugin, the signal can leave from another place than where it is recorded: a second TheUmbrella in the DAW,
        // which calls send() from its own track, and so from its own thread. While the song plays, both go by its position,
        // because a DAW may work one track out ahead of another; while it doesn't, by counting from the first block sent.
        // Asked for as a pass begins: whether this output is such a place, and whether the song is playing.
        struct Elsewhere { bool on = false, rolling = false; };
        std::function<Elsewhere (int out)> elsewhere;
        static constexpr long long kNoTime = std::numeric_limits<long long>::min();
        bool lostTheSong() const { return broken.load(); }   // it stopped, started or jumped in the middle of a pass

        // audio thread of the other one: true if it has written the block. `song`: the position in samples, or kNoTime when it isn't playing
        bool send (float* const* outs, int numOut, int n, long long song)
        {
            const Inside here (inside);
            if (mode.load() != recording || ! split) return false;
            if (follow (sent, n, song))
            {
                if (origin.load() == kNoTime) origin = sent + (rolling ? lead : 0);
                const long long from = sent - origin.load();
                for (int c = 0; c < numOut; ++c) if (outs[c] != nullptr)
                    for (int i = 0; i < n; ++i) { const long long k = from + i; outs[c][i] = k >= 0 && k < (long long) a.size() ? a[(size_t) k] : 0.0f; }
                sent += n;
            }
            else for (int c = 0; c < numOut; ++c) if (outs[c] != nullptr) std::memset (outs[c], 0, sizeof (float) * (size_t) n);
            return true;
        }

        // plays two versions of the same passage round and round, one at a time (choose())
        // with `sides`: those two are the left, and these the right
        struct Right { const Mono& original; const Mono& captured; };
        void audition (const Mono& original, const Mono& captured, double deviceRate, int left, int right, float db, double fromSeconds = 0.0, const Right* sides = nullptr)
        {
            stop();
            rate = deviceRate;
            a = resample (original, kRate, rate);
            b = resample (captured, kRate, rate);
            aR = sides != nullptr ? resample (sides->original, kRate, rate) : Mono();
            bR = sides != nullptr ? resample (sides->captured, kRate, rate) : Mono();
            const float g = std::pow (10.0f, db / 20.0f);
            for (auto* v : { &a, &b, &aR, &bR }) for (auto& x : *v) x *= g;
            b.resize (a.size(), 0.0f);
            if (sides != nullptr) { aR.resize (a.size(), 0.0f); bR.resize (a.size(), 0.0f); }
            out = left; out2 = right; blend = second.load() ? 1.0f : 0.0f;
            begin (playing, a.empty() ? 0 : (size_t) (fromSeconds * rate) % a.size());
        }
        void choose (bool captured) { second = captured; }
        bool choseCaptured() const { return second.load(); }

        // returns once the audio thread has let go of the buffers
        void stop()
        {
            mode = idle;
            while (inside.load() > 0) juce::Thread::sleep (1);
        }

        bool active() const { return mode.load() != idle; }
        int output() const { return out.load(); }
        bool isRecording() const { return mode.load() == recording; }
        bool finished() const { return done.load(); }
        double progress() const { return length == 0 ? 0.0 : std::min (1.0, (double) pos.load() / (double) length); }
        size_t position() const { return pos.load(); }
        double seconds() const { return (double) pos.load() / rate; }
        float takePeak() { return peak.exchange (0.0f); }   // the loudest return since the last look, for a meter

        // the recordings at 48 kHz, once finished: one for each input, in the order they were asked for
        std::vector<Mono> results() const { std::vector<Mono> v; for (auto& g : got) v.push_back (resample (g, rate, kRate)); return v; }

        // ---- audio thread: true if it has taken the block ----
        bool process (const float* const* ins, int numIn, float* const* outs, int numOut, int n, long long song = kNoTime)
        {
            const Inside here (inside);
            const int m = mode.load();
            if (m == idle) return false;
            if (m == recording && split) { hear (ins, numIn, n, song); for (int c = 0; c < numOut; ++c) if (outs[c] != nullptr) std::memset (outs[c], 0, sizeof (float) * (size_t) n); return true; }
            for (int c = 0; c < numOut; ++c) if (outs[c] != nullptr) std::memset (outs[c], 0, sizeof (float) * (size_t) n);
            size_t p = pos.load();
            float* o1 = out >= 0 && out < numOut ? outs[out] : nullptr;
            float* o2 = out2 >= 0 && out2 < numOut ? outs[out2] : nullptr;
            if (m == recording)
            {
                const int take = (int) std::min<size_t> ((size_t) n, length - std::min (length, p));
                float top = peak.load();
                for (size_t k = 0; k < in.size(); ++k)
                {
                    const float* x = in[k] >= 0 && in[k] < numIn ? ins[in[k]] : nullptr;
                    if (x == nullptr) continue;
                    for (int i = 0; i < take; ++i) { got[k][p + (size_t) i] = x[i]; top = std::max (top, std::abs (x[i])); }
                }
                if (o1 != nullptr) for (int i = 0; i < take && p + (size_t) i < a.size(); ++i) o1[i] = a[p + (size_t) i];
                p += (size_t) take;
                peak = top;
                if (p >= length) { done = true; mode = idle; }
            }
            else if (! a.empty())
            {
                const float want = second.load() ? 1.0f : 0.0f, step = (float) (1.0 / (0.02 * rate));   // 20 ms from one to the other
                for (int i = 0; i < n; ++i)
                {
                    blend += juce::jlimit (-step, step, want - blend);
                    const float v = a[p] * (1.0f - blend) + b[p] * blend;
                    if (o1 != nullptr) o1[i] = v;
                    if (o2 != nullptr) o2[i] = aR.empty() ? v : aR[p] * (1.0f - blend) + bR[p] * blend;
                    if (++p >= a.size()) p = 0;
                }
            }
            pos = p;
            return true;
        }

    private:
        enum Mode { idle, recording, playing };
        struct Inside   // stop() waits until nobody is; there can be two, each on a thread of its own
        {
            explicit Inside (std::atomic<int>& c) : count (c) { ++count; }
            ~Inside() { --count; }
            std::atomic<int>& count;
        };

        // keeps one end's place, `mine`: by the song while it plays, by itself if not. False when it can't go on.
        bool follow (long long& mine, int, long long song)
        {
            if (broken.load()) return false;
            if (rolling != (song != kNoTime)) { broken = true; return false; }
            if (mine == kNoTime) { mine = rolling ? song : 0; return true; }
            if (rolling && std::abs (song - mine) > 2) { broken = true; return false; }   // some DAWs are a sample off now and then
            return true;
        }
        void hear (const float* const* ins, int numIn, int n, long long song)
        {
            if (! rolling && origin.load() == kNoTime) return;   // nothing has been sent yet
            if (! follow (heard, n, song)) return;
            const long long zero = origin.load();
            const long long from = zero == kNoTime ? 0 : heard - zero + early;   // a little before the start: this end may be the one that is ahead
            heard += n;
            if (zero == kNoTime) return;
            float top = peak.load();
            for (size_t k = 0; k < in.size(); ++k)
                if (const float* x = in[k] >= 0 && in[k] < numIn ? ins[in[k]] : nullptr; x != nullptr)
                    for (int i = 0; i < n; ++i) if (const long long at = from + i; at >= 0 && at < (long long) length) { got[k][(size_t) at] = x[i]; top = std::max (top, std::abs (x[i])); }
            peak = top;
            const auto p = (size_t) juce::jlimit (0LL, (long long) length, from + n);
            pos = p;
            if (p >= length) { done = true; mode = idle; }
        }
        bool split = false, rolling = false;
        long long lead = 0, early = 0, sent = kNoTime, heard = kNoTime;   // each of the last two belongs to one end's thread
        std::atomic<long long> origin { kNoTime };
        std::atomic<bool> broken { false };
        void begin (Mode m, size_t from = 0) { pos = from; done = false; peak = 0.0f; mode = m; }
        std::atomic<int> mode { idle };
        std::atomic<int> inside { 0 };
        std::atomic<bool> done { false }, second { false };
        std::atomic<size_t> pos { 0 };
        std::atomic<float> peak { 0.0f };
        double rate = kRate;
        std::atomic<int> out { 0 };
        int out2 = -1;
        std::vector<int> in;
        float blend = 0.0f;
        size_t length = 0;
        Mono a, b, aR, bR;
        std::vector<Mono> got;
    };

    inline constexpr const char* kBlendOf = "A blend of ";   // starts the source of a mix of finished NAMs or IRs

    // ------------------------------------------------------------------------------------------------- the saved capture
    struct Package
    {
        juce::File folder;

        static juce::File home() { return edition::documentsFor ("TheUmbrella captures"); }
        juce::File recording() const { return folder.getChildFile ("recording.wav"); }
        juce::File notes() const { return folder.getChildFile ("capture.json"); }
        juce::File notebook() const { return folder.getChildFile ("TheUmbrella.ipynb"); }
        juce::File model() const { return folder.getChildFile (folder.getFileName() + ".nam"); }
        juce::String name() const { return folder.getFileName(); }
        // a ring's left and right are two captures that belong together: each knows its side and the other's folder
        bool isRight() const { return juce::JSON::parse (notes())["side"].toString() == "right"; }
        Package partner() const
        {
            const auto n = juce::JSON::parse (notes())["pairedWith"].toString();
            const Package p { n.isEmpty() ? juce::File() : folder.getSiblingFile (n) };
            return n.isNotEmpty() && p.recording().existsAsFile() ? p : Package {};
        }
        juce::File forColab() const { return folder.getChildFile ("For Colab"); }   // a pair's, on the left side: both recordings and the notebook
        juce::File original() const { return folder.getChildFile ("before the edit").getChildFile ("recording.wav"); }   // an edited capture's
        juce::var edit() const { return original().existsAsFile() ? juce::JSON::parse (notes())["edit"] : juce::var(); }
        juce::File micsFolder() const { return folder.getChildFile ("mics"); }
        juce::Array<juce::File> mics() const
        {
            auto v = micsFolder().findChildFiles (juce::File::findFiles, false, "*.wav");
            v.sort();
            return v;
        }

        // the mics a mix was made of, each lined up and full length so it can be trained by itself too, and how they were set
        bool saveMics (const XRay& x, const std::vector<LayerSetting>& set, const XRay::Curve& trimmed = {}) const
        {
            juce::Array<juce::var> list;
            bool ok = true;
            for (size_t i = 0; i < x.size(); ++i)
            {
                auto* o = new juce::DynamicObject();
                o->setProperty ("name", x.all()[i]->name);
                o->setProperty ("inTheMix", set[i].on);
                if (x.all()[i]->timed || i == 0) o->setProperty ("heardLaterBySamples", x.lateness (i));
                o->setProperty ("nudgedBySamples", set[i].nudge);
                o->setProperty ("turnedOver", x.signOf (i, set[i], true) < 0);
                o->setProperty ("levelDb", set[i].levelDb);
                if (x.all()[i]->spot >= 0) { o->setProperty ("spotOnTheRing", x.all()[i]->spot + 1); o->setProperty ("distancePutBack", set[i].apart); }
                list.add (juce::var (o));
                auto v = shifted (x.all()[i]->audio, x.delayOf (i, set[i], true));
                if (x.signOf (i, set[i], true) < 0) for (auto& s : v) s = -s;
                const auto file = juce::File::createLegalFileName (juce::String (i + 1) + " " + x.all()[i]->name) + ".wav";
                ok &= writeWav (micsFolder().getChildFile (file), v);
            }
            auto info = juce::JSON::parse (notes());
            if (auto* o = info.getDynamicObject()) {
                o->setProperty ("mics", list);
                juce::Array<juce::var> cut;   // what was taken out of the mix where the mics pile up; the separate mics are untouched
                for (int p = 0; p < XRay::kPoints; p += 6) { auto* c = new juce::DynamicObject(); c->setProperty ("hz", juce::roundToInt (XRay::hz (p))); c->setProperty ("db", juce::roundToInt (trimmed[(size_t) p] * 10) / 10.0); cut.add (juce::var (c)); }
                o->setProperty ("overlapTrimmed", cut);
            }
            return ok && notes().replaceWithText (juce::JSON::toString (info));
        }

        // a new folder (an earlier capture of the same name is never written over)
        static Package save (const juce::File& parent, const juce::String& wanted, const Report& r, From from, const juce::String& source, juce::String& err)
        {
            auto name = juce::File::createLegalFileName (wanted).trim();
            if (name.isEmpty()) name = "Capture";
            Package p { parent.getNonexistentChildFile (name, "", true) };
            if (! p.folder.createDirectory() || ! writeWav (p.recording(), r.aligned))
            {
                err = "Couldn't save to " + p.folder.getFullPathName();
                return {};
            }
            auto* o = new juce::DynamicObject();
            juce::var v (o);
            o->setProperty ("name", wanted);
            o->setProperty ("made", juce::Time::getCurrentTime().toISO8601 (true));
            o->setProperty ("from", from == From::outboard ? "outboard" : from == From::daw ? source.startsWith (kBlendOf) ? "a blend of finished captures" : "recorded in a DAW" : "plugin chain");
            o->setProperty ("source", source);
            o->setProperty ("testSignal", "NAM v3_0_0");
            o->setProperty ("delayRemoved", r.delay);
            o->setProperty ("upsideDown", r.inverted);
            o->setProperty ("peakDb", r.peakDb);
            o->setProperty ("noiseDb", r.noiseDb);
            o->setProperty ("turnedDownDb", r.gainDb);
            juce::Array<juce::var> list;
            for (auto& c : r.checks)
            {
                auto* k = new juce::DynamicObject();
                k->setProperty ("check", c.name); k->setProperty ("result", c.value); k->setProperty ("text", c.text);
                k->setProperty ("state", c.state == Check::good ? "good" : c.state == Check::note ? "note" : "problem");
                list.add (juce::var (k));
            }
            o->setProperty ("checks", list);
            p.notes().replaceWithText (juce::JSON::toString (v));
            return p;
        }

        // the name of a pair that isn't there yet, without its L and R
        static juce::String freePair (const juce::File& parent, const juce::String& wanted)
        {
            auto name = juce::File::createLegalFileName (wanted).trim();
            if (name.isEmpty()) name = "Capture";
            auto taken = [&] (const juce::String& n) { return parent.getChildFile (n + " L").exists() || parent.getChildFile (n + " R").exists(); };
            auto free = name;
            for (int i = 2; taken (free); ++i) free = name + " " + juce::String (i);
            return free;
        }

        // "Name L" and "Name R", neither over an earlier one. `l` and `r`: each side's own report, with its recording in it.
        static Package savePair (const juce::File& parent, const juce::String& wanted, const Report& l, const Report& r, From from, const juce::String& source, juce::String& err)
        {
            const auto free = freePair (parent, wanted);
            const auto left = save (parent, free + " L", l, from, source, err);
            if (err.isNotEmpty()) return {};
            const auto right = save (parent, free + " R", r, from, source, err);
            if (err.isNotEmpty()) return {};
            if (! left.pairWith (right)) err = "Couldn't save to " + left.folder.getFullPathName();
            return left;
        }

        // this is the left side
        bool pairWith (const Package& right) const
        {
            auto tell = [] (const Package& p, const char* side, const Package& other)
            {
                auto info = juce::JSON::parse (p.notes());
                if (auto* o = info.getDynamicObject()) { o->setProperty ("side", side); o->setProperty ("pairedWith", other.name()); }
                return p.notes().replaceWithText (juce::JSON::toString (info));
            };
            return tell (*this, "left", right) && tell (right, "right", *this);
        }

        // an edited copy of this capture in a new folder, with the recording it was made from beside it. This one isn't touched.
        Package saveEdited (const juce::File& parent, const juce::String& wanted, const Mono& before, const Mono& after, const juce::var& settings, juce::String& err) const
        {
            auto name = juce::File::createLegalFileName (wanted).trim();
            if (name.isEmpty()) name = "Capture edited";
            Package p { parent.getNonexistentChildFile (name, "", true) };
            auto info = juce::JSON::parse (notes());
            if (info.getDynamicObject() == nullptr) info = juce::var (new juce::DynamicObject());
            auto* o = info.getDynamicObject();
            o->setProperty ("name", wanted);
            o->setProperty ("made", juce::Time::getCurrentTime().toISO8601 (true));
            o->setProperty ("peakDb", toDb (peakOf (after)));
            if (! o->hasProperty ("editedFrom")) o->setProperty ("editedFrom", this->name());
            o->setProperty ("edit", settings);
            if (auto* d = o->getProperty ("details").getDynamicObject()) d->setProperty ("name", wanted);
            for (auto* gone : { "side", "pairedWith" }) o->removeProperty (gone);
            if (! p.original().getParentDirectory().createDirectory() || ! writeWav (p.original(), before) || ! writeWav (p.recording(), after) || ! p.notes().replaceWithText (juce::JSON::toString (info)))
            {
                err = "Couldn't save to " + p.folder.getFullPathName();
                return {};
            }
            return p;
        }

        static std::vector<Package> all()   // newest first
        {
            std::vector<Package> v;
            for (auto& f : home().findChildFiles (juce::File::findDirectories, false)) if (Package p { f }; p.recording().existsAsFile()) v.push_back (p);
            std::sort (v.begin(), v.end(), [] (const Package& x, const Package& y) { return x.recording().getLastModificationTime() > y.recording().getLastModificationTime(); });
            return v;
        }
    };

    // ----------------------------------------------------------------------------------------------------- the .nam back
    struct Score
    {
        double error = 1.0;        // on playing it never trained on: 0.01 is 1%
        Mono original, captured;   // that passage, both ways, lined up
        long lag = 0;              // samples the recording was later than the .nam
        juce::String problem;      // why there is no score
        const char* words() const { return error < 0.01 ? "Very close" : error < 0.03 ? "Close" : error < 0.08 ? "Fair" : "Not a good match"; }
    };

    inline std::unique_ptr<nam::DSP> openNam (const juce::File& namFile, juce::String& problem)
    {
        std::unique_ptr<nam::DSP> m;
        try
        {
           #if JUCE_WINDOWS
            m = nam::get_dsp (std::filesystem::path (namFile.getFullPathName().toWideCharPointer()));
           #else
            m = nam::get_dsp (std::filesystem::path (namFile.getFullPathName().toStdString()));
           #endif
        }
        catch (const std::exception& e) { problem = juce::String ("This .nam can't be read: ") + e.what(); return nullptr; }
        if (m == nullptr) { problem = "This .nam can't be read."; return nullptr; }
        if (const double r = m->GetExpectedSampleRate(); r > 0 && std::abs (r - kRate) > 1.0) { problem = "This .nam wasn't made from a 48 kHz recording."; return nullptr; }
        return m;
    }

    // a sound played through a .nam; empty if it was cancelled
    inline Mono through (nam::DSP& m, const Mono& x, const std::function<bool (double)>& progress = {})
    {
        constexpr int block = 512;
        m.Reset (kRate, block);
        Mono y (x.size(), 0.0f);
        std::vector<float> i1 (block), o1 (block);
        for (size_t p = 0; p < x.size(); p += block)
        {
            const int k = (int) std::min<size_t> (block, x.size() - p);
            std::copy_n (x.begin() + (long) p, k, i1.begin());
            float* i[1] = { i1.data() }; float* o[1] = { o1.data() };
            m.process (i, o, k);
            std::copy_n (o1.begin(), k, y.begin() + (long) p);
            if (progress && (p / block) % 64 == 0 && ! progress ((double) p / (double) x.size())) return {};
        }
        return y;
    }

    // Not on the message thread for a big model: it plays ten seconds through it.
    // `step`: for the right side of a pair, the left's lag, so that the two originals are heard as they were recorded
    inline Score score (const juce::File& namFile, const Mono& signal, const Mono& recording, const long* step = nullptr)
    {
        Score s;
        const auto m = openNam (namFile, s.problem);
        if (m == nullptr) return s;
        const size_t from = at (180.6), pad = at (0.4), n = at (9);   // the quiet before the last passage, then the passage
        const Mono y = through (*m, Mono (signal.begin() + (long) from, signal.end()));
        // the trainer takes out the last few samples of delay itself, so the two are lined up again here
        const Mono rec (recording.begin() + (long) from, recording.end());
        const int reach = (int) at (0.03);
        Mono shifted ((size_t) reach, 0.0f);
        shifted.insert (shifted.end(), rec.begin(), rec.end());
        const auto match = latency::correlate (y, shifted, 0, 2 * reach);
        const long lag = match.lag - reach;   // the recording is this much later
        s.original.assign (n, 0.0f); s.captured.assign (n, 0.0f);
        for (size_t i = 0; i < n; ++i)
        {
            const long j = (long) (pad + i) + lag;
            if (j >= 0 && j < (long) rec.size()) s.original[i] = rec[(size_t) j];
            s.captured[i] = y[pad + i];
        }
        s.error = errorRatio (s.original, 0, s.captured, 0, n);
        s.lag = lag;
        if (step != nullptr) for (size_t i = 0; i < n; ++i)
        {
            const long j = (long) (pad + i) + *step;
            s.original[i] = j >= 0 && j < (long) rec.size() ? rec[(size_t) j] : 0.0f;
        }
        return s;
    }
}
