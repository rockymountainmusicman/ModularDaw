#pragma once

// The tape machine (phase 1 version: a clean multitrack, no tape sound yet).
//
// Each console channel has a TapeTrack between its input and the channel strip, as on an in-line console:
//   In n  >  Tape n  >  Channel n      (all normalled on the patchbay)
//   stopped, or a track with nothing recorded:  you hear the input only when the track is armed (REC) or DIR is on
//   playing, track not armed:                   the track plays its takes
//   recording, track armed:                     the input is recorded to a WAV file and passes through
// A device input is heard only when its track is armed or on direct monitoring (DIR): an unarmed track with nothing
// on tape is silent, so open microphones stay out of the mix. DIR hears the input straight from the interface, in the
// audio callback, before the console (Console::directMonitor); the track then passes nothing itself, so the input is
// not heard twice, but it still records. Anything patched into the In jack other than a device input passes as before.
// Takes are kept, never overwritten: a punch-in is a new take laid over the older ones for its length only.
//
// The audio thread never opens, writes or deletes files: recording goes through a background writer
// (ThreadedWriter), playback through a read-ahead reader (BufferingAudioReader), and lists of takes are swapped in
// without locks and freed on the message thread.
#include <juce_audio_formats/juce_audio_formats.h>
#include "engine/Graph.h"
#include "engine/Handoff.h"
#include "Edition.h"
#include "Transport.h"
#include "MidiTrack.h"
#include "TapeMachine.h"

#include <cstring>
#include <array>
#include <map>
#include <limits>
#include <set>


// A take is a window onto a WAV file: it plays file samples [offset, offset + length) at tape position start, with
// fades at either end. Edits never touch the file; they replace the take with a new one.
struct Take
{
    juce::File file;
    int64_t start = 0, offset = 0, length = 0;         // samples
    int64_t fadeIn = 0, fadeOut = 0;                   // samples
    int fadeInCurve = 0, fadeOutCurve = 0;             // the fades' shapes (fadeShape below)
    float gain = 1.0f;                                 // clip gain (the waveform editor's Gain and Normalize)
    int64_t fileLength = 0;                            // the whole recording, for trims
    std::shared_ptr<juce::AudioFormatReader> reader;   // read-ahead reader (a split half gets its own)
    std::atomic<bool> muted { false };
    // declick edges (not saved, set by TakeList::markEdges): a take that starts or ends inside its recording with no
    // fade there would jump straight to (or from) the middle of the wave and click, so it gets a few milliseconds of
    // fade at that edge. Not where the next piece of the same recording carries straight on (a split).
    std::atomic<int32_t> edgeIn { 0 }, edgeOut { 0 };

    int64_t end() const { return start + length; }
    int64_t fadeInLen() const  { return std::max<int64_t> (fadeIn, edgeIn.load (std::memory_order_relaxed)); }
    int64_t fadeOutLen() const { return std::max<int64_t> (fadeOut, edgeOut.load (std::memory_order_relaxed)); }

    // the fade shapes: 0 equal power (the default), 1 linear, 2 S-curve, 3 fast (most of the change early),
    // 4 slow (most of it late). x runs 0 to 1 from silence to full level.
    static constexpr int kCurves = 5;
    static const char* curveName (int c)
    {
        switch (c) { case 1: return "Linear"; case 2: return "S-curve"; case 3: return "Fast"; case 4: return "Slow"; default: return "Equal power"; }
    }
    static float fadeShape (int curve, float x)
    {
        x = std::clamp (x, 0.0f, 1.0f);
        switch (curve)
        {
            case 1: return x;
            case 2: return 0.5f - 0.5f * std::cos (3.14159265f * x);
            case 3: return 1.0f - (1.0f - x) * (1.0f - x);
            case 4: return x * x;
            default: return std::sin (1.5707963f * x);
        }
    }

    // gain at tape position p (inside the take)
    float gainAt (int64_t p) const
    {
        float g = 1.0f;
        const int64_t in = fadeInLen(), out = fadeOutLen();
        if (in > 0 && p - start < in)  g *= fadeShape (fadeIn > 0 ? fadeInCurve : 1, (float) (p - start) / (float) in);
        if (out > 0 && end() - p < out) g *= fadeShape (fadeOut > 0 ? fadeOutCurve : 1, (float) (end() - p) / (float) out);
        return g;
    }
    bool fadingOver (int64_t a, int64_t b) const
    {
        const int64_t in = fadeInLen(), out = fadeOutLen();
        return (in > 0 && a - start < in) || (out > 0 && end() - b < out);
    }
};

struct TakeList
{
    std::vector<std::shared_ptr<Take>> takes;   // oldest first: later takes play over earlier ones

    // the declick edges (Take::edgeIn / edgeOut), `len` samples long at most
    void markEdges (int32_t len) const
    {
        for (auto& t : takes)
        {
            auto carriesOn = [&] (bool before)
            {
                for (auto& o : takes)
                    if (o != t && o->file == t->file && ! o->muted.load()
                        && (before ? (o->end() == t->start && o->offset + o->length == t->offset)
                                   : (o->start == t->end() && t->offset + t->length == o->offset)))
                        return true;
                return false;
            };
            const int32_t cap = (int32_t) std::min<int64_t> (len, t->length / 2);
            t->edgeIn.store (t->fadeIn == 0 && t->offset > 0 && ! carriesOn (true) ? cap : 0);
            t->edgeOut.store (t->fadeOut == 0 && t->fileLength > 0 && t->offset + t->length < t->fileLength && ! carriesOn (false) ? cap : 0);
        }
    }
};

class TapeTrack final : public mdaw::Processor
{
public:
    explicit TapeTrack (Transport& t) : transport (t) {}
    ~TapeTrack() override { delete pending.exchange (nullptr); delete retired.exchange (nullptr); delete active; }

    std::atomic<bool> armed { false };
    int laneHeight = 0;                      // message thread: its lane's height on the Reel (0 = the normal one)
    juce::uint32 laneColour = 0;             // and its colour there (0 = none: the usual blue)
    std::atomic<bool> direct { false };      // DIR: the input is heard before the console, not through this track
    std::atomic<bool> liveInput { true };    // the In jack carries a device input (set by the console's patching)
    std::atomic<juce::AudioFormatWriter::ThreadedWriter*> writer { nullptr };   // set while recording
    int64_t recordStart = 0;                                                     // message thread

    // message thread: the takes as the audio thread will see them
    std::shared_ptr<TakeList> takes = std::make_shared<TakeList>();
    bool hasTakes() const { return ! takes->takes.empty(); }

    // message thread: hand a new list of takes to the audio thread (retried by collect() if one is still on its way)
    std::function<void()> beforeChange;   // the deck's undo history takes a snapshot first

    void publish (std::shared_ptr<TakeList> list)
    {
        if (beforeChange) beforeChange();
        takes = std::move (list);
        const double sr = transport.sampleRate.load();
        takes->markEdges ((int32_t) std::lround ((sr > 0 ? sr : 48000.0) * 0.003));   // 3 ms, as at the cuts
        waiting = true;
        collect();
    }

    // message thread, from a timer: frees what the audio thread handed back and posts a waiting list
    void collect()
    {
        delete retired.exchange (nullptr);
        if (waiting && pending.load() == nullptr && retired.load() == nullptr)
        {
            pending.store (new Snapshot { takes });
            waiting = false;
        }
    }

    // the first seconds after the loop start, read ahead into memory: the disk readers buffer forward from where the
    // tape is, so after the jump back they would come up empty
    struct LoopCache
    {
        const TakeList* list = nullptr;   // the takes it was read for
        int64_t from = 0, to = 0;
        struct Part { const Take* take; int64_t base; std::vector<float> samples, samplesR; };   // from tape position base (R: stereo takes only)
        std::vector<Part> parts;
    };
    mdaw::Handoff<LoopCache> loopCache;
    // message thread: what the cache was built for
    std::shared_ptr<TakeList> cachedFor;
    int64_t cachedFrom = -1, cachedTo = -1;

    void process (const mdaw::StereoBuf* in, mdaw::StereoBuf* out, int n) override
    {
        if (retired.load() == nullptr)
            if (auto* p = pending.exchange (nullptr)) { retired.store (active); active = p; }
        const LoopCache* lc = loopCache.current();
        if (lc != nullptr && (active == nullptr || lc->list != active->list.get())) lc = nullptr;

        const int st = transport.state.load();
        const int64_t pos = transport.position.load();
        const bool arm = armed.load();
        // the tape starts from silence each time it rolls: the machine's delay line and filters would otherwise still
        // hold the last moment of the previous playback and play it out as a click (Umberto, December 26: clicks at the
        // beginning of bounces, and of playback)
        if (st != Transport::stopped && ! rolling) { colour.reset(); colourR.reset(); }
        rolling = st != Transport::stopped;

        if (st == Transport::recording && arm)
        {
            if (auto* w = writer.load())
            {
                const float* ch[1] = { in[0].l };
                w->write (ch, n);
            }
            if (punchRec.load())
            {
                // a punch: the old part plays up to the punch-in point and after the punch-out point, and you hear
                // the input in between (the whole pass is recorded, so the edges have room for their crossfades)
                if (active == nullptr || active->list->takes.empty())
                {
                    std::memset (out[0].l, 0, sizeof (float) * (size_t) n);
                    std::memset (out[0].r, 0, sizeof (float) * (size_t) n);
                }
                else playTape (out, pos, n, lc);
                const int64_t a = std::max (pos, punchFrom.load()), b = std::min (pos + n, punchTo.load());
                if (b > a)
                {
                    if (hearsInput (true))
                    {
                        std::memcpy (out[0].l + (a - pos), in[0].l + (a - pos), sizeof (float) * (size_t) (b - a));
                        std::memcpy (out[0].r + (a - pos), in[0].r + (a - pos), sizeof (float) * (size_t) (b - a));
                    }
                    else
                    {
                        std::memset (out[0].l + (a - pos), 0, sizeof (float) * (size_t) (b - a));
                        std::memset (out[0].r + (a - pos), 0, sizeof (float) * (size_t) (b - a));
                    }
                }
                return;
            }
            passIf (hearsInput (true), in, out, n);
            return;
        }

        const bool monitorArmed = arm && ! transport.offline.load();
        if (st == Transport::stopped || monitorArmed || active == nullptr || active->list->takes.empty())
        {
            passIf (hearsInput (arm), in, out, n);
            return;
        }
        playTape (out, pos, n, lc);
    }

    // set by the deck for a punch recording: where the input goes onto tape (audio thread reads)
    std::atomic<bool> punchRec { false };
    std::atomic<int64_t> punchFrom { 0 }, punchTo { 0 };

private:
    void playTape (mdaw::StereoBuf* out, const int64_t pos, const int n, const LoopCache* lc)
    {
        // playing: tape only, silence where nothing was recorded. Later takes play over earlier ones; inside a fade
        // the later take crossfades with whatever is under it. A stereo take (a 2-channel WAV, such as a rendered
        // instrument) plays its two sides; a mono one the same on both.
        std::memset (out[0].l, 0, sizeof (float) * (size_t) n);
        std::memset (out[0].r, 0, sizeof (float) * (size_t) n);
        bool stereo = false;
        const int machine = transport.machine.load();
        if (machine > 0) std::memset (onTape.data(), 0, (size_t) n);
        for (auto& t : active->list->takes)
        {
            const int64_t a = std::max (pos, t->start), b = std::min (pos + n, t->end());
            if (b <= a || t->reader == nullptr || t->muted.load()) continue;
            if (machine > 0) std::memset (onTape.data() + (a - pos), 1, (size_t) (b - a));
            const int count = (int) (b - a);
            const bool st = t->reader->numChannels > 1;
            stereo = stereo || st;
            float* dest[2] = { scratch.data(), scratchR.data() };
            const LoopCache::Part* part = nullptr;
            if (lc != nullptr && a >= lc->from && b <= lc->to)
                for (auto& pt : lc->parts) if (pt.take == t.get() && a >= pt.base && b <= pt.base + (int64_t) pt.samples.size()) part = &pt;
            if (part != nullptr)
            {
                std::memcpy (scratch.data(), part->samples.data() + (a - part->base), sizeof (float) * (size_t) count);
                if (st && part->samplesR.size() == part->samples.size())
                    std::memcpy (scratchR.data(), part->samplesR.data() + (a - part->base), sizeof (float) * (size_t) count);
                else std::memcpy (scratchR.data(), scratch.data(), sizeof (float) * (size_t) count);
                // keep the disk reader buffering from where the memory runs out
                const int64_t resume = part->base + (int64_t) part->samples.size();
                if (resume < t->end()) { float two[2]; float* o2[2] = { two, two + 1 }; t->reader->read (o2, st ? 2 : 1, t->offset + (resume - t->start), 1); }
            }
            else
            {
                t->reader->read (dest, st ? 2 : 1, t->offset + (a - t->start), count);
                if (! st) std::memcpy (scratchR.data(), scratch.data(), sizeof (float) * (size_t) count);
            }
            float* o = out[0].l + (a - pos);
            float* oR = out[0].r + (a - pos);
            const bool fading = t->fadingOver (a, b);
            const float clipGain = t->gain;
            if (! fading)
            {
                if (clipGain == 1.0f)
                {
                    std::memcpy (o, scratch.data(), sizeof (float) * (size_t) count);
                    std::memcpy (oR, scratchR.data(), sizeof (float) * (size_t) count);
                }
                else for (int i = 0; i < count; ++i) { o[i] = scratch[(size_t) i] * clipGain; oR[i] = scratchR[(size_t) i] * clipGain; }
            }
            else
                for (int i = 0; i < count; ++i)
                {
                    const float g = t->gainAt (a + i);
                    o[i] = o[i] * (1.0f - g) + scratch[(size_t) i] * g * clipGain;
                    oR[i] = oR[i] * (1.0f - g) + scratchR[(size_t) i] * g * clipGain;
                }
        }
        colour.process (out[0].l, onTape.data(), n, machine, transport.machineDrive.load(), transport.sampleRate.load());
        if (stereo) colourR.process (out[0].r, onTape.data(), n, machine, transport.machineDrive.load(), transport.sampleRate.load());
        else std::memcpy (out[0].r, out[0].l, sizeof (float) * (size_t) n);
    }

public:
    // the tape machine's transport delay (wow and flutter need a little), compensated by the console
    int latencySamples() const override { return transport.machine.load() > 0 ? tape::Colour::latency (transport.sampleRate.load()) : 0; }

private:
    struct Snapshot { std::shared_ptr<TakeList> list; };
    Transport& transport;
    std::array<float, mdaw::kMaxBlock> scratch {}, scratchR {};
    std::array<uint8_t, mdaw::kMaxBlock> onTape {};   // where a take is under the head (hiss only there)
    tape::Colour colour, colourR;   // R: for stereo takes
    bool rolling = false;           // audio thread: the transport was moving at the last block
    Snapshot* active = nullptr;                      // audio thread
    std::atomic<Snapshot*> pending { nullptr }, retired { nullptr };
    bool waiting = false;

    // whether this track lets its input through: a device input only when armed, not on DIR (DIR hears it before
    // the console) and not monitored on the interface; anything else patched in always
    bool hearsInput (bool arm) const { return ! liveInput.load() || (arm && ! direct.load() && ! transport.interfaceMonitor.load()); }

    static void passIf (bool hear, const mdaw::StereoBuf* in, mdaw::StereoBuf* out, int n)
    {
        if (hear) { pass (in, out, n); return; }
        std::memset (out[0].l, 0, sizeof (float) * (size_t) n);
        std::memset (out[0].r, 0, sizeof (float) * (size_t) n);
    }

    static void pass (const mdaw::StereoBuf* in, mdaw::StereoBuf* out, int n)
    {
        std::memcpy (out[0].l, in[0].l, sizeof (float) * (size_t) n);
        std::memcpy (out[0].r, in[0].r, sizeof (float) * (size_t) n);
    }
};

// Message-thread side of the machine: transport buttons, files, takes.
class TapeDeck
{
public:
    Transport transport;

    TapeDeck() { io.startThread(); }
    ~TapeDeck() { stop(); tracks.clear(); midiTracks.clear(); io.stopThread (2000); }

    // the console tells the deck which tracks it has, in order, and what to call them
    struct TrackRef { TapeTrack* track; std::string name; };
    void setTracks (std::vector<TrackRef> t)
    {
        tracks = std::move (t);
        for (auto& r : tracks) r.track->beforeChange = [this] { remember(); };
        // a punch on approval stays only while its track is still here
        pendingPunch.erase (std::remove_if (pendingPunch.begin(), pendingPunch.end(), [this] (const PendingPunch& p)
        {
            for (auto& r : tracks) if (r.track == p.track) return false;
            return true;
        }), pendingPunch.end());
    }
    const std::vector<TrackRef>& trackList() const { return tracks; }

    // and its instrument tracks, whose MIDI clips sit on the reel below the tape tracks
    struct MidiRef { MidiTrack* track; std::string name; };
    void setMidiTracks (std::vector<MidiRef> t)
    {
        for (auto& r : midiTracks) r.track->beforeChange = nullptr;
        midiTracks = std::move (t);
        for (auto& r : midiTracks) r.track->beforeChange = [this] { remember(); };
    }

    // ---- undo (Ctrl Z) and redo (Ctrl Y / Ctrl Shift Z), 100 steps: every change to the takes and MIDI clips (moves,
    // trims, splits, fades, mutes, duplicates, deletes, dropped files, recordings, piano roll edits) ----
    // Each change publishes a new list, and the deck keeps the lists from before it; everything changed while one
    // click or key is handled is one step. Lists are shared, so a step costs a few pointers, not copies.
    // The console's own moves (faders, knobs, cords, tracks coming and going) ride along in each step as `extra`,
    // which the deck keeps without looking inside (ConsoleHistory in History.h supplies and restores it).
    // Tracks are kept by their place on the reel, so a step still applies after the console has been rebuilt.
    static constexpr int kUndoSteps = 100;

    struct Snapshot
    {
        std::vector<std::shared_ptr<TakeList>> tapes;
        std::vector<std::vector<bool>> takeMutes;
        std::vector<std::shared_ptr<ClipList>> midis;
        std::vector<std::vector<bool>> clipMutes;
        std::shared_ptr<void> extra;
    };
    std::function<std::shared_ptr<void>()> captureExtra;                 // the console as it is now
    std::function<void (const std::shared_ptr<void>&)> restoreExtra;    // put the console back (before the takes go back)
    std::function<void()> beforeRemember;                                // a console move still waiting becomes its own step first

    // the takes and clips as they are now, with the console's state
    Snapshot captureNow (bool withExtra = true) const { return capture (withExtra); }

    // a step made elsewhere (the console's history): undo goes back to it
    void push (Snapshot s)
    {
        if (restoring) return;
        undoStack.push_back (std::move (s));
        if ((int) undoStack.size() > kUndoSteps) undoStack.erase (undoStack.begin());
        redoStack.clear();
    }

    // before a change: keep how things are now (once per edit: a drag that touches two tracks is one step)
    void remember()
    {
        if (restoring || inEdit) return;
        inEdit = true;
        if (beforeRemember) beforeRemember();
        push (capture());
        juce::MessageManager::callAsync ([this, alive = std::weak_ptr<int> (lifetime)] { if (! alive.expired()) inEdit = false; });
    }
    bool isRestoring() const { return restoring; }

    // waits (up to 200 ms) until the audio thread has run two more blocks
    void waitForAudio()
    {
        const auto b0 = transport.blocks.load();
        for (int i = 0; i < 200 && transport.blocks.load() - b0 < 2; ++i) juce::Thread::sleep (1);
    }
    void endEdit() { inEdit = false; }   // the edit is over (the message loop does this itself; tests call it)

    // every recording a take uses now, or would use again after an undo or a redo (full paths)
    std::set<juce::String> filesInUse() const
    {
        std::set<juce::String> in;
        auto add = [&in] (const std::shared_ptr<TakeList>& l) { if (l != nullptr) for (auto& t : l->takes) in.insert (t->file.getFullPathName()); };
        for (auto& r : tracks) add (r.track->takes);
        for (auto* stack : { &undoStack, &redoStack })
            for (auto& snap : *stack) for (auto& l : snap.tapes) add (l);
        return in;
    }

    // only the recordings the takes on the tracks use now
    std::set<juce::String> filesOnTape() const
    {
        std::set<juce::String> in;
        for (auto& r : tracks) if (auto l = r.track->takes) for (auto& t : l->takes) in.insert (t->file.getFullPathName());
        return in;
    }

    bool canUndo() const { return ! undoStack.empty() && ! isRecording(); }
    bool canRedo() const { return ! redoStack.empty() && ! isRecording(); }
    int undoSteps() const { return (int) undoStack.size(); }
    bool undo() { return step (undoStack, redoStack); }
    bool redo() { return step (redoStack, undoStack); }
    void clearHistory() { undoStack.clear(); redoStack.clear(); inEdit = false; }
    const std::vector<MidiRef>& midiList() const { return midiTracks; }

    // a track renamed on the reel (midi = an instrument track; index = its place in trackList or midiList). The
    // console keeps the names, so it sets this and hands the deck fresh lists.
    std::function<void (bool midi, int index, const std::string& name)> onRename;
    void rename (bool midi, int index, const std::string& name) { if (onRename) onRename (midi, index, name); }

    double beatsPerSample() const { return midiTracks.empty() ? 0.0 : midiTracks.front().track->beatsPerSample(); }

    void locate (int64_t samples) { if (! isRecording()) transport.position = std::max<int64_t> (0, samples); }

    // ---- editing (message thread). Each edit publishes a new take list; the files are never changed. ----
    using TakePtr = std::shared_ptr<Take>;

    static int indexOf (const TapeTrack& tr, const Take* t)
    {
        auto& v = tr.takes->takes;
        for (size_t i = 0; i < v.size(); ++i) if (v[i].get() == t) return (int) i;
        return -1;
    }

    // a copy of a take with its own settings (the reader is shared unless fresh is true)
    TakePtr copyOf (const Take& t, bool fresh = false)
    {
        auto c = std::make_shared<Take>();
        c->file = t.file; c->start = t.start; c->offset = t.offset; c->length = t.length;
        c->fadeIn = t.fadeIn; c->fadeOut = t.fadeOut; c->fileLength = t.fileLength; c->gain = t.gain;
        c->fadeInCurve = t.fadeInCurve; c->fadeOutCurve = t.fadeOutCurve;
        c->muted = t.muted.load();
        c->reader = fresh ? openReader (t.file) : t.reader;
        return c;
    }

    void replaceTake (TapeTrack& tr, const Take* old, std::vector<TakePtr> with)
    {
        auto list = std::make_shared<TakeList> (*tr.takes);
        const int i = indexOf (tr, old);
        if (i < 0) return;
        list->takes.erase (list->takes.begin() + i);
        list->takes.insert (list->takes.begin() + i, with.begin(), with.end());
        tr.publish (list);
    }

    void bringToTop (TapeTrack& tr, const Take* t)
    {
        const int i = indexOf (tr, t);
        if (i < 0) return;
        auto list = std::make_shared<TakeList> (*tr.takes);
        auto keep = list->takes[(size_t) i];
        list->takes.erase (list->takes.begin() + i);
        list->takes.push_back (keep);
        tr.publish (list);
    }

    void toggleMute (Take& t) { remember(); t.muted = ! t.muted.load(); }

    void removeTake (TapeTrack& tr, const Take* t) { replaceTake (tr, t, {}); }

    // a copy of the take right after it on the same track, on top (it gets its own reader); returns the copy
    Take* duplicate (TapeTrack& tr, const Take* t)
    {
        auto c = copyOf (*t, true);
        c->start = t->end();
        auto list = std::make_shared<TakeList> (*tr.takes);
        list->takes.push_back (c);
        tr.publish (list);
        return c.get();
    }

    // splits at tape position at; the right half gets its own reader
    void split (TapeTrack& tr, const Take* t, int64_t at)
    {
        if (at <= t->start + 64 || at >= t->end() - 64) return;
        auto left = copyOf (*t), right = copyOf (*t, true);
        left->length = at - t->start;
        left->fadeIn = std::min<int64_t> (t->fadeIn, left->length / 2); left->fadeOut = 0;      // the left half keeps the fade-in
        right->start = at; right->offset = t->offset + (at - t->start); right->length = t->end() - at;
        right->fadeIn = 0; right->fadeOut = std::min<int64_t> (t->fadeOut, right->length / 2);  // the right half the fade-out
        replaceTake (tr, t, { left, right });
    }

    // takes a..b out of a take: the rest stays where it is in time, with 3 ms fades at the cuts so they don't click.
    // One step in the history (the split halves are put back in one go).
    void cutRange (TapeTrack& tr, const Take* t, int64_t a, int64_t b)
    {
        a = std::max (a, t->start); b = std::min (b, t->end());
        if (b - a < 64) return;
        const int i = indexOf (tr, t);
        if (i < 0) return;
        const int64_t f = (int64_t) (transport.sampleRate.load() * 0.003);
        std::vector<TakePtr> keep;
        if (a > t->start + 64)
        {
            auto left = copyOf (*t);
            left->length = a - t->start;
            left->fadeIn = std::min<int64_t> (t->fadeIn, left->length / 2);
            left->fadeOut = std::min<int64_t> (f, left->length / 2);
            keep.push_back (left);
        }
        if (b < t->end() - 64)
        {
            auto right = copyOf (*t, true);
            right->start = b; right->offset = t->offset + (b - t->start); right->length = t->end() - b;
            right->fadeIn = std::min<int64_t> (f, right->length / 2);
            right->fadeOut = std::min<int64_t> (t->fadeOut, right->length / 2);
            keep.push_back (right);
        }
        replaceTake (tr, t, keep);
    }

    // moves a take in time, and to another track if to is not the same; it lands on top there
    void move (TapeTrack& from, const Take* t, int64_t newStart, TapeTrack& to)
    {
        auto moved = copyOf (*t);
        moved->start = std::max<int64_t> (0, newStart);
        if (&from == &to) { replaceTake (from, t, { moved }); return; }
        replaceTake (from, t, {});
        auto list = std::make_shared<TakeList> (*to.takes);
        list->takes.push_back (moved);
        to.publish (list);
    }

    // new edges in tape positions, kept inside the recording
    void trim (TapeTrack& tr, const Take* t, int64_t newStart, int64_t newEnd)
    {
        auto c = copyOf (*t);
        const int64_t fileStartPos = t->start - t->offset;                  // where file sample 0 sits on the tape
        newStart = std::clamp<int64_t> (newStart, fileStartPos, t->end() - 64);
        newEnd = std::clamp<int64_t> (newEnd, newStart + 64, fileStartPos + t->fileLength);
        c->start = newStart; c->offset = newStart - fileStartPos; c->length = newEnd - newStart;
        c->fadeIn = std::min (c->fadeIn, c->length / 2); c->fadeOut = std::min (c->fadeOut, c->length / 2);
        replaceTake (tr, t, { c });
    }

    void setGain (TapeTrack& tr, const Take* t, float gain)
    {
        auto c = copyOf (*t);
        c->gain = std::clamp (gain, 0.0f, 16.0f);
        replaceTake (tr, t, { c });
    }

    void setFades (TapeTrack& tr, const Take* t, int64_t in, int64_t outLen, int inCurve = -1, int outCurve = -1)
    {
        auto c = copyOf (*t);
        c->fadeIn = std::clamp<int64_t> (in, 0, t->length / 2);
        c->fadeOut = std::clamp<int64_t> (outLen, 0, t->length / 2);
        if (inCurve >= 0) c->fadeInCurve = std::clamp (inCurve, 0, Take::kCurves - 1);
        if (outCurve >= 0) c->fadeOutCurve = std::clamp (outCurve, 0, Take::kCurves - 1);
        replaceTake (tr, t, { c });
    }

    // A crossfade where two pieces meet at `join`: the left one runs on past the join and the right one starts before
    // it (as far as their recordings allow, up to len / 2 each way), and the right one fades in over the left with the
    // chosen curve. Returns the overlap it made (0 if neither piece has any recording to spare).
    int64_t crossfade (TapeTrack& tr, const Take* left, const Take* right, int64_t len, int curve)
    {
        const int li = indexOf (tr, left), ri = indexOf (tr, right);
        if (li < 0 || ri < 0 || left == right || len < 2) return 0;
        const int64_t join = right->start;
        const int64_t spareL = left->fileLength - (left->offset + left->length);   // recording after the left piece's end
        const int64_t spareR = right->offset;                                       // recording before the right piece's start
        const int64_t half = std::min ({ len / 2, std::max<int64_t> (0, spareL - (left->end() - join)), spareR,
                                         right->length / 2 });
        if (half <= 0 && left->end() <= join) return 0;
        auto l = copyOf (*left), r = copyOf (*right);
        l->length = (join + half) - l->start;       // the left one plays to the end of the overlap...
        l->fadeOut = 0;                            // ...at full level, under the right one's fade-in
        r->start = join - half; r->offset -= half; r->length += half;
        const int64_t overlap = l->end() - r->start;
        r->fadeIn = std::clamp<int64_t> (overlap, 0, r->length / 2);
        r->fadeInCurve = std::clamp (curve, 0, Take::kCurves - 1);
        // the right one must come after the left in the list, so it plays over it
        auto list = std::make_shared<TakeList> (*tr.takes);
        const int first = std::min (li, ri);
        list->takes.erase (list->takes.begin() + std::max (li, ri));
        list->takes.erase (list->takes.begin() + first);
        list->takes.insert (list->takes.begin() + first, { l, r });
        tr.publish (list);
        return overlap;
    }

    // The joins inside [a, b] on a track, each as (lower take, upper take, the edge): where one take gives way to
    // another, either end to start (a split, an edit) or a take laid over another (a punch: its start and its end)
    struct Join { const Take* under; const Take* over; int64_t at; bool overEnds; };
    std::vector<Join> joinsIn (const TapeTrack& tr, int64_t a, int64_t b) const
    {
        std::vector<Join> v;
        const auto& list = tr.takes->takes;
        const int64_t tol = (int64_t) (transport.sampleRate.load() * 0.002);
        for (size_t i = 0; i < list.size(); ++i)
        {
            auto& t = list[i];
            if (t->muted.load()) continue;
            for (const bool atEnd : { false, true })
            {
                const int64_t edge = atEnd ? t->end() : t->start;
                if (edge < a || edge > b) continue;
                const Take* under = nullptr;
                for (size_t j = 0; j < list.size(); ++j)
                {
                    if (j == i || list[j]->muted.load()) continue;
                    auto& u = list[j];
                    const bool covers = j < i && u->start < edge - tol && u->end() > edge + tol;            // t is laid over u
                    const bool meets = ! atEnd && std::abs (u->end() - edge) <= tol && u->start < t->start;  // u ends where t starts
                    if (covers || meets) { under = u.get(); break; }
                }
                if (under != nullptr) v.push_back ({ under, t.get(), edge, atEnd });
            }
        }
        return v;
    }

    // Crossfades every join inside [a, b] across that stretch: the upper take starts at a and fades in to b (or runs on
    // to b and fades out from a), as far as its recording allows. A take that ends where the next starts gets the
    // overlap made for it (crossfade() above). Returns how many joins it faded (one undo step each).
    int crossfadeRange (TapeTrack& tr, int64_t a, int64_t b, int curve)
    {
        if (b - a < 2) return 0;
        int made = 0;
        std::map<const Take*, const Take*> now;   // a take already given its fade at one edge, by its new copy
        auto current = [&now] (const Take* p) { while (now.count (p) > 0) p = now[p]; return p; };
        for (auto j : joinsIn (tr, a, b))
        {
            j.over = current (j.over); j.under = current (j.under);
            if (indexOf (tr, j.over) < 0 || indexOf (tr, j.under) < 0) continue;
            const Take& t = *j.over;
            if (! j.overEnds && std::abs (j.under->end() - j.at) <= (int64_t) (transport.sampleRate.load() * 0.002))
            {   // end to start
                if (crossfade (tr, j.under, j.over, b - a, curve) > 0) ++made;
                continue;
            }
            auto c = copyOf (t);
            if (! j.overEnds)
            {
                const int64_t from = std::max (a, t.start - t.offset);   // as early as its recording goes
                c->offset = t.offset - (t.start - from);
                c->length = t.length + (t.start - from);
                c->start = from;
                c->fadeIn = std::clamp<int64_t> (b - from, 0, c->length / 2);
                c->fadeInCurve = std::clamp (curve, 0, Take::kCurves - 1);
            }
            else
            {
                const int64_t spare = t.fileLength - (t.offset + t.length);
                const int64_t to = std::min (b, t.end() + std::max<int64_t> (0, spare));
                c->length = to - t.start;
                c->fadeOut = std::clamp<int64_t> (to - a, 0, c->length / 2);
                c->fadeOutCurve = std::clamp (curve, 0, Take::kCurves - 1);
            }
            now[&t] = c.get();
            replaceTake (tr, &t, { c });
            ++made;
        }
        return made;
    }

    // Joins everything on a track into one take (Umberto, December 26: once the punches are clean, one piece): the
    // takes are played as the reel plays them, fades and crossfades and clip gain included, into a new WAV beside them
    // (32-bit float), which then stands alone on the track. The recordings stay in the folder, so Ctrl Z brings the
    // separate takes back. Returns the new take, or null if there was nothing to join.
    TakePtr consolidate (TapeTrack& tr)
    {
        const auto list = tr.takes;
        int64_t s0 = std::numeric_limits<int64_t>::max(), s1 = 0;
        bool stereo = false;
        std::vector<std::pair<std::shared_ptr<Take>, std::unique_ptr<juce::AudioFormatReader>>> src;
        juce::WavAudioFormat wav;
        for (auto& t : list->takes)
        {
            if (t->muted.load() || t->length <= 0) continue;
            std::unique_ptr<juce::AudioFormatReader> rd (wav.createReaderFor (t->file.createInputStream().release(), true));
            if (rd == nullptr) continue;
            stereo = stereo || rd->numChannels > 1;
            s0 = std::min (s0, t->start); s1 = std::max (s1, t->end());
            src.push_back ({ t, std::move (rd) });
        }
        if (src.size() < 2 || s1 <= s0) return nullptr;
        const double sr = transport.sampleRate.load();
        const auto dir = src.front().first->file.getParentDirectory();
        const auto out = dir.getNonexistentChildFile (src.front().first->file.getFileNameWithoutExtension() + " joined", ".wav", true);
        {
            auto os = std::make_unique<juce::FileOutputStream> (out);
            if (! os->openedOk()) return nullptr;
            std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (os.get(), sr, stereo ? 2u : 1u, 32, {}, 0));
            if (w == nullptr) return nullptr;
            os.release();
            constexpr int N = 16384;
            juce::AudioBuffer<float> mix (2, N), in (2, N);
            for (int64_t p = s0; p < s1; p += N)
            {
                const int n = (int) std::min<int64_t> (N, s1 - p);
                mix.clear();
                for (auto& [t, rd] : src)   // oldest first: later takes over earlier ones, inside a fade crossfading
                {
                    const int64_t a = std::max (p, t->start), b = std::min (p + n, t->end());
                    if (b <= a) continue;
                    const int count = (int) (b - a);
                    in.clear();
                    rd->read (&in, 0, count, t->offset + (a - t->start), true, true);
                    if (rd->numChannels < 2) in.copyFrom (1, 0, in, 0, 0, count);
                    for (int c = 0; c < 2; ++c)
                    {
                        float* o = mix.getWritePointer (c, (int) (a - p));
                        const float* x = in.getReadPointer (c);
                        for (int i = 0; i < count; ++i)
                        {
                            const float g = t->fadingOver (a + i, a + i + 1) ? t->gainAt (a + i) : 1.0f;
                            o[i] = o[i] * (1.0f - g) + x[i] * g * t->gain;
                        }
                    }
                }
                w->writeFromAudioSampleBuffer (mix, 0, n);
            }
        }
        auto one = restoreTake (out, s0, 0, s1 - s0, 0, 0, false);
        if (one == nullptr) return nullptr;
        auto fresh = std::make_shared<TakeList>();
        for (auto& t : list->takes) if (t->muted.load()) fresh->takes.push_back (t);   // muted ones stay, still muted
        fresh->takes.push_back (one);
        tr.publish (fresh);
        return one;
    }

    // the furthest point anything is recorded to, in samples
    int64_t lastSample() const
    {
        int64_t e = 0;
        for (auto& r : tracks) for (auto& t : r.track->takes->takes) e = std::max (e, t->end());
        for (auto& m : midiTracks) e = std::max (e, (int64_t) (m.track->lastBeat() / m.track->beatsPerSample()));
        return e;
    }

    // used by sessions to rebuild a take from what was saved
    TakePtr restoreTake (const juce::File& f, int64_t start, int64_t offset, int64_t length, int64_t fin, int64_t fout, bool muted)
    {
        auto r = openReader (f);
        if (r == nullptr) return nullptr;
        auto t = std::make_shared<Take>();
        t->file = f; t->fileLength = r->lengthInSamples;
        t->offset = std::clamp<int64_t> (offset, 0, t->fileLength);
        t->length = std::clamp<int64_t> (length, 0, t->fileLength - t->offset);
        t->start = start; t->fadeIn = fin; t->fadeOut = fout; t->muted = muted;
        t->reader = std::move (r);
        return t->length > 0 ? t : nullptr;
    }
    void setFolder (const juce::File& f) { folder = f; }

    juce::File reelFolder() const { return folder; }

    bool isRecording() const { return transport.state.load() == Transport::recording; }
    bool isRolling() const   { return transport.state.load() != Transport::stopped; }

    // with the loop on, Play always starts at the top of the loop
    void play()
    {
        if (isRolling()) return;
        if (transport.loopOn.load() && transport.hasArea()) locate (transport.loopStart.load());
        transport.state = Transport::playing;
    }

    // how late the input reaches the tape after what you heard: the interface's round trip (measured by loopback
    // calibration, Latency.h, or what the driver reports) plus the console's own plugin delay. A new take is laid that
    // much earlier, so it lines up with what was playing when you played it. The app keeps this up to date.
    std::atomic<int> recordLatency { 0 };   // samples
    // the recording format, from Session settings: 16 or 24-bit, or 32-bit float WAV (saved with the session)
    std::atomic<int> recordBits { 32 };
    double sessionSampleRate = 0;           // the rate a loaded session was made at (0 = new or not known)

    // starts recording every armed track from where the tape is (punch in when already playing). With start false
    // everything is made ready but the tape stays stopped: the click's count-in starts it on the exact sample
    // (transport.state = recording, on the audio thread), or abandonRecording() takes it back.
    bool record (bool startNow = true)
    {
        if (isRecording()) return true;
        int armedCount = 0;
        for (auto& t : tracks) if (t.track->armed.load()) ++armedCount;
        for (auto& m : midiTracks) if (m.track->armed.load()) { ++armedCount; m.track->beginRecording(); }
        if (armedCount == 0) return false;

        ensureFolder();
        const double sr = transport.sampleRate.load();
        const int64_t start = transport.position.load();
        // a punch: only if the punch-out point is still ahead (a pass started inside the range punches in at once)
        punchPass = transport.punching() && start < transport.punchOut.load();
        if (punchPass) { discardPunch(); punchPassIn = std::max (start, transport.punchIn.load()); punchPassOut = transport.punchOut.load(); }
        for (auto& t : tracks)
        {
            if (! t.track->armed.load()) continue;
            auto file = nextTakeFile (t.name);
            std::unique_ptr<juce::OutputStream> stream (file.createOutputStream().release());
            if (stream == nullptr) continue;
            juce::WavAudioFormat wav;
            const int bits = recordBits.load() == 16 ? 16 : recordBits.load() == 24 ? 24 : 32;
            std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (stream.get(), sr, 1, (unsigned int) bits, {}, 0));
            if (w == nullptr) continue;
            stream.release();   // the writer owns it now
            t.track->recordStart = start;
            t.track->punchFrom = punchPassIn; t.track->punchTo = punchPassOut; t.track->punchRec = punchPass;
            files[t.track] = file;
            t.track->writer.store (new juce::AudioFormatWriter::ThreadedWriter (w.release(), io, 1 << 17));
        }
        if (startNow) transport.state = Transport::recording;
        return true;
    }

    // a recording made ready by record (false) that never started (Stop during the count-in): nothing is kept
    void abandonRecording()
    {
        if (isRecording()) { stop(); return; }
        std::vector<std::pair<TapeTrack*, juce::AudioFormatWriter::ThreadedWriter*>> done;
        for (auto& t : tracks)
            if (auto* w = t.track->writer.exchange (nullptr)) done.push_back ({ t.track, w });
        waitForAudio();
        for (auto& [track, w] : done) { delete w; files[track].deleteFile(); track->punchRec = false; }
        punchPass = false;
        for (auto& m : midiTracks) if (m.track->armed.load()) m.track->beginRecording();
    }

    void stop()
    {
        const bool wasRecording = isRecording();
        const int64_t stopAt = transport.position.load();
        transport.state = Transport::stopped;
        if (! wasRecording) return;

        // take the writers off the audio thread, wait until it has finished any block that used them, then close them
        std::vector<std::pair<TapeTrack*, juce::AudioFormatWriter::ThreadedWriter*>> done;
        for (auto& t : tracks)
            if (auto* w = t.track->writer.exchange (nullptr)) done.push_back ({ t.track, w });
        waitForAudio();

        for (auto& [track, w] : done)
        {
            delete w;   // flushes and closes the file
            if (track->punchRec.load())
            {
                track->punchRec = false;
                if (stopAt > punchPassIn) addPunchTake (*track, files[track], track->recordStart, recordLatency.load(), punchPassIn, std::min (stopAt, punchPassOut));
            }
            else addTake (*track, files[track], track->recordStart, recordLatency.load());
        }
        punchPass = false;
        for (auto& m : midiTracks)
        {
            if (! m.track->armed.load()) continue;
            int k = 1;
            for (auto& c : m.track->list().clips) if (c->name.startsWith (juce::String (m.name) + " take ")) ++k;
            if (auto clip = m.track->finishRecording (stopAt, juce::String (m.name) + " take " + juce::String (k))) m.track->add (clip);
        }
    }

    // ---- punch in / punch out ----
    // A punch recording lays only the punch range onto tape, as a new take over the old part, with a crossfade at each
    // edge (smartEdge below). Until you keep it, it is on approval: Compare plays the old part instead, Discard takes the
    // punch away again and leaves the track as it was, Keep makes it part of the track. Recording again while one is
    // waiting is a retake: the waiting punch goes. The old takes are never changed either way.
    struct PendingPunch { TapeTrack* track; Take* take; };
    bool punchWaiting() const { return ! pendingPunch.empty(); }
    const std::vector<PendingPunch>& pendingPunches() const { return pendingPunch; }
    bool comparingPunch() const { return comparing; }

    // the punch takes still on the tracks (a step back with undo can take one away)
    void prunePunch()
    {
        pendingPunch.erase (std::remove_if (pendingPunch.begin(), pendingPunch.end(), [] (const PendingPunch& p) { return indexOf (*p.track, p.take) < 0; }),
                            pendingPunch.end());
        if (pendingPunch.empty()) comparing = false;
    }

    // play the old part (true) or the punch (false), to compare before keeping it
    void comparePunch (bool hearOld)
    {
        prunePunch();
        comparing = hearOld && ! pendingPunch.empty();
        for (auto& p : pendingPunch) p.take->muted = comparing;
    }
    void keepPunch()
    {
        comparePunch (false);
        pendingPunch.clear();
    }
    void discardPunch()
    {
        prunePunch();
        if (pendingPunch.empty()) return;
        auto gone = std::move (pendingPunch);
        pendingPunch.clear(); comparing = false;
        for (auto& p : gone) removeTake (*p.track, p.take);
        endEdit();
    }

    // the crossfade length the punch edges use when the material either side is alike (the same part played again);
    // unlike material gets a longer equal-power fade (x 2.5), and an edge into silence only a short click guard
    std::atomic<double> punchFadeMs { 10.0 };
    // Rec from a stop with punch on starts this many bars before the punch-in point; after the punch-out point the tape
    // runs on this many bars and stops by itself (-1: it keeps rolling until you stop it)
    std::atomic<int> preRollBars { 2 }, postRollBars { 1 };
    bool punchPassRecording() const { return punchPass && isRecording(); }
    int64_t punchPassEnd() const { return punchPassOut; }

    // where the punch's edges went and how they were faded (for the reel and the tests)
    struct EdgeChoice { int64_t at = 0, length = 0; int curve = 0; float match = 0; bool intoSilence = false; };
    EdgeChoice lastIn, lastOut;

    // the clips' mute switch changes in place: remember first
    void toggleMute (MidiClip& c) { remember(); c.muted = ! c.muted.load(); }

    void returnToZero() { if (! isRecording()) transport.position = 0; }
    void nudge (double seconds)
    {
        if (isRecording()) return;
        const auto p = transport.position.load() + (int64_t) (seconds * transport.sampleRate.load());
        transport.position = std::max<int64_t> (0, p);
    }

    double seconds() const { return (double) transport.position.load() / transport.sampleRate.load(); }

    void collect()
    {
        for (auto& t : tracks) { t.track->collect(); t.track->loopCache.collect(); }
        updateLoopCaches();
        for (auto& m : midiTracks) m.track->collect();
    }

private:
    juce::TimeSliceThread io { "Tape I/O" };
    std::vector<TrackRef> tracks;
    std::vector<MidiRef> midiTracks;
    std::map<TapeTrack*, juce::File> files;
    juce::File folder;

public:
    // message thread: reads the start of the loop area into memory for each tape track whose takes or loop changed
    void updateLoopCaches()
    {
        const bool on = transport.loopOn.load() && transport.hasArea();
        const int64_t from = on ? transport.loopStart.load() : -1;
        const int64_t to = on ? std::min (transport.loopEnd.load(), from + (int64_t) (3.0 * transport.sampleRate.load())) : -1;
        for (auto& r : tracks)
        {
            auto& tr = *r.track;
            if (tr.cachedFor == tr.takes && tr.cachedFrom == from && tr.cachedTo == to) continue;
            tr.cachedFor = tr.takes; tr.cachedFrom = from; tr.cachedTo = to;
            auto c = std::make_shared<TapeTrack::LoopCache>();
            c->list = tr.takes.get(); c->from = from; c->to = to;
            if (on)
                for (auto& t : tr.takes->takes)
                {
                    const int64_t a = std::max (from, t->start), b = std::min (to, t->end());
                    if (b <= a) continue;
                    juce::WavAudioFormat wav;
                    std::unique_ptr<juce::AudioFormatReader> rd (wav.createReaderFor (t->file.createInputStream().release(), true));
                    if (rd == nullptr) continue;
                    const bool st = rd->numChannels > 1;
                    TapeTrack::LoopCache::Part p { t.get(), a, std::vector<float> ((size_t) (b - a)), std::vector<float> (st ? (size_t) (b - a) : 0) };
                    float* d[2] = { p.samples.data(), st ? p.samplesR.data() : nullptr };
                    rd->read (d, st ? 2 : 1, t->offset + (a - t->start), (int) (b - a));
                    c->parts.push_back (std::move (p));
                }
            tr.loopCache.publish (c);
        }
    }

    // the session folder's "Reel 1", made on first use
    void ensureFolder()
    {
        if (folder != juce::File()) return;
        const auto root = edition::documents().getChildFile ("Sessions");
        folder = root.getChildFile (juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S")).getChildFile ("Reel 1");
        folder.createDirectory();
    }

    // while a render runs faster than real time, tape reads wait for the disk instead of playing silence
    void setReadTimeouts (int ms)
    {
        for (auto& r : tracks)
            for (auto& t : r.track->takes->takes)
                if (auto* b = dynamic_cast<juce::BufferingAudioReader*> (t->reader.get())) b->setReadTimeout (ms);
    }

    std::shared_ptr<juce::AudioFormatReader> openReader (const juce::File& file)
    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> r (wav.createReaderFor (file.createInputStream().release(), true));
        if (r == nullptr || r->lengthInSamples <= 0) return nullptr;
        auto* buffered = new juce::BufferingAudioReader (r.release(), io, (int) (4 * transport.sampleRate.load()));
        buffered->setReadTimeout (0);
        return std::shared_ptr<juce::AudioFormatReader> (buffered);
    }

private:

    juce::File nextTakeFile (const std::string& name) const
    {
        const auto base = juce::File::createLegalFileName (juce::String (name));
        for (int k = 1;; ++k)
        {
            auto f = folder.getChildFile (base + " take " + juce::String (k) + ".wav");
            if (! f.exists()) return f;
        }
    }

    bool punchPass = false, comparing = false;
    int64_t punchPassIn = 0, punchPassOut = 0;
    std::vector<PendingPunch> pendingPunch;

    // the old part under a stretch of tape, as it plays (the takes in order, each over the ones before it), mono
    std::vector<float> renderBase (const TakeList& list, int64_t from, int n) const
    {
        std::vector<float> out ((size_t) std::max (0, n), 0.0f), tmp ((size_t) std::max (0, n));
        for (auto& t : list.takes)
        {
            const int64_t a = std::max (from, t->start), b = std::min (from + n, t->end());
            if (b <= a || t->muted.load()) continue;
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatReader> rd (wav.createReaderFor (t->file.createInputStream().release(), true));
            if (rd == nullptr) continue;
            float* d[1] = { tmp.data() };
            rd->read (d, 1, t->offset + (a - t->start), (int) (b - a));
            for (int64_t p = a; p < b; ++p)
            {
                const float g = t->gainAt (p);
                auto& o = out[(size_t) (p - from)];
                o = o * (1.0f - g) + tmp[(size_t) (p - a)] * g * t->gain;
            }
        }
        return out;
    }

    // The crossfade at one edge of a punch. Around the punch point (+/- 15 ms) it looks for the place where the new
    // recording and the old part are most alike, so the join is least audible, and fades there. How alike they are
    // there also sets the fade: alike (the same part played again, in phase) gets a short linear crossfade; unlike gets a
    // longer equal-power one so the level doesn't dip; into or out of silence gets only a 2 ms click guard.
    EdgeChoice smartEdge (const TakeList& base, const std::vector<float>& rec, int64_t recFrom, int64_t edge) const
    {
        const double sr = transport.sampleRate.load();
        const int search = (int) (0.015 * sr), win = std::max (32, (int) (0.010 * sr)), hop = std::max (1, (int) (sr / 6000.0));
        const int64_t from = edge - search - win;
        const int span = 2 * (search + win);
        const auto old = renderBase (base, from, span);
        auto newAt = [&] (int64_t p) { const int64_t k = p - recFrom; return k >= 0 && k < (int64_t) rec.size() ? rec[(size_t) k] : 0.0f; };
        double oldE = 0, newE = 0;
        for (int i = 0; i < span; ++i) { oldE += (double) old[(size_t) i] * old[(size_t) i]; const float y = newAt (from + i); newE += (double) y * y; }
        EdgeChoice c;
        c.at = edge;
        const double quiet = 1.0e-7 * span;   // about -70 dBFS
        if (oldE < quiet || newE < quiet)
        {
            c.length = std::max<int64_t> (16, (int64_t) (0.002 * sr)); c.curve = 1; c.intoSilence = true;
            return c;
        }
        double best = 1.0e300, bestCorr = 0;
        for (int d = -search; d <= search; d += hop)
        {
            double diff = 0, xy = 0, xx = 0, yy = 0;
            for (int i = -win / 2; i < win / 2; i += 2)
            {
                const int64_t p = edge + d + i;
                const float x = old[(size_t) (p - from)], y = newAt (p);
                diff += (double) (x - y) * (x - y); xy += (double) x * y; xx += (double) x * x; yy += (double) y * y;
            }
            const double norm = diff / std::max (1.0e-12, xx + yy);
            const double cost = norm + 0.15 * std::abs ((double) d) / search;   // a little pull towards the point you set
            if (cost < best) { best = cost; c.at = edge + d; bestCorr = xy / std::sqrt (std::max (1.0e-24, xx * yy)); }
        }
        c.match = (float) bestCorr;
        const double ms = punchFadeMs.load();
        if (bestCorr > 0.6) { c.length = (int64_t) (ms * 0.001 * sr); c.curve = 1; }
        else { c.length = (int64_t) (ms * 2.5 * 0.001 * sr); c.curve = 0; }
        c.length = std::max<int64_t> (16, c.length);
        return c;
    }

    // the punch take: the recording, cut to the punch range with its crossfades, laid over the old part on approval
    void addPunchTake (TapeTrack& track, const juce::File& file, int64_t start, int64_t early, int64_t in, int64_t out)
    {
        auto reader = openReader (file);
        if (reader == nullptr) return;
        const int64_t fileStartPos = start - std::max<int64_t> (0, early);   // where file sample 0 sits on the tape
        const int64_t fileLen = reader->lengthInSamples;
        const double sr = transport.sampleRate.load();
        const int64_t margin = (int64_t) (0.05 * sr);
        // the recording around each edge, to compare with the old part
        auto readRec = [&] (int64_t from, int n)
        {
            std::vector<float> v ((size_t) n, 0.0f);
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatReader> rd (wav.createReaderFor (file.createInputStream().release(), true));
            const int64_t k0 = std::max<int64_t> (0, from - fileStartPos), k1 = std::min (fileLen, from + n - fileStartPos);
            if (rd != nullptr && k1 > k0) { float* d[1] = { v.data() + (k0 - (from - fileStartPos)) }; rd->read (d, 1, k0, (int) (k1 - k0)); }
            return v;
        };
        const auto& base = *track.takes;
        const auto recIn = readRec (in - margin, (int) (2 * margin));
        lastIn = smartEdge (base, recIn, in - margin, in);
        EdgeChoice cOut;
        const bool cutShort = out < punchPassOut;   // stopped inside the range: no recording past the end to fade over
        if (! cutShort) { const auto recOut = readRec (out - margin, (int) (2 * margin)); cOut = smartEdge (base, recOut, out - margin, out); }
        else { cOut.at = out; cOut.length = std::max<int64_t> (16, (int64_t) (0.005 * sr)); cOut.curve = 1; }
        lastOut = cOut;

        auto take = std::make_shared<Take>();
        take->file = file; take->fileLength = fileLen;
        const int64_t recStart = std::max<int64_t> (0, fileStartPos), recEnd = fileStartPos + fileLen;
        const int64_t a = std::clamp<int64_t> (lastIn.at - lastIn.length / 2, recStart, recEnd);
        const int64_t b = std::clamp<int64_t> (cOut.at + (cutShort ? 0 : cOut.length / 2), a, recEnd);
        if (b - a < 64) { return; }
        take->start = a; take->offset = a - fileStartPos; take->length = b - a;
        take->fadeIn = std::min (lastIn.at + lastIn.length / 2 - a, take->length / 2);
        take->fadeOut = std::min (cOut.length, take->length / 2);
        take->fadeInCurve = lastIn.curve; take->fadeOutCurve = cOut.curve;
        take->reader = std::move (reader);
        auto list = std::make_shared<TakeList> (*track.takes);
        list->takes.push_back (take);
        track.publish (list);
        pendingPunch.push_back ({ &track, take.get() });
    }

    std::vector<Snapshot> undoStack, redoStack;
    bool inEdit = false, restoring = false;
    std::shared_ptr<int> lifetime = std::make_shared<int> (0);

    Snapshot capture (bool withExtra = true) const
    {
        Snapshot s;
        for (auto& r : tracks)
        {
            s.tapes.push_back (r.track->takes);
            std::vector<bool> m;
            for (auto& t : r.track->takes->takes) m.push_back (t->muted.load());
            s.takeMutes.push_back (std::move (m));
        }
        for (auto& r : midiTracks)
        {
            auto l = r.track->listPtr();
            s.midis.push_back (l);
            std::vector<bool> m;
            for (auto& c : l->clips) m.push_back (c->muted.load());
            s.clipMutes.push_back (std::move (m));
        }
        if (withExtra && captureExtra) s.extra = captureExtra();
        return s;
    }

    void restore (const Snapshot& s)
    {
        restoring = true;
        if (restoreExtra && s.extra != nullptr) restoreExtra (s.extra);   // may rebuild the console (and hand us new tracks)
        for (size_t i = 0; i < s.tapes.size() && i < tracks.size(); ++i)
        {
            tracks[i].track->publish (s.tapes[i]);
            for (size_t k = 0; k < s.tapes[i]->takes.size() && k < s.takeMutes[i].size(); ++k) s.tapes[i]->takes[k]->muted = (bool) s.takeMutes[i][k];
        }
        for (size_t i = 0; i < s.midis.size() && i < midiTracks.size(); ++i)
        {
            midiTracks[i].track->publish (s.midis[i]);
            for (size_t k = 0; k < s.midis[i]->clips.size() && k < s.clipMutes[i].size(); ++k) s.midis[i]->clips[k]->muted = (bool) s.clipMutes[i][k];
        }
        restoring = false;
    }

    bool step (std::vector<Snapshot>& from, std::vector<Snapshot>& to)
    {
        if (from.empty() || isRecording()) return false;
        to.push_back (capture());
        if ((int) to.size() > kUndoSteps) to.erase (to.begin());
        auto s = std::move (from.back());
        from.pop_back();
        restore (s);
        inEdit = false;
        return true;
    }

    // early: lay the take this many samples before start (latency correction); what would fall before 0 is trimmed
    void addTake (TapeTrack& track, const juce::File& file, int64_t start, int64_t early = 0)
    {
        auto reader = openReader (file);
        if (reader == nullptr) return;
        auto take = std::make_shared<Take>();
        take->file = file; take->fileLength = reader->lengthInSamples;
        take->start = start - std::max<int64_t> (0, early);
        if (take->start < 0) { take->offset = std::min (-take->start, take->fileLength); take->start = 0; }
        take->length = take->fileLength - take->offset;
        if (take->length <= 0) return;
        take->reader = std::move (reader);
        auto list = std::make_shared<TakeList> (*track.takes);
        list->takes.push_back (take);
        track.publish (list);
    }
};
