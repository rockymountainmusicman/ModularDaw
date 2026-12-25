#pragma once

// MIDI on the reel: each instrument track has a MidiTrack holding clips of notes, played to its instrument with the
// tape and recorded from the keyboard when the track is armed.
//
// Clips are in beats (quarter notes), not samples, so they follow the tempo. Like a tape take, a clip is a window onto
// its notes: it plays the notes in [offset, offset + length) of its own time at reel beat start. Edits never change a
// clip in place; they swap in a new list of clips (the audio thread reads a list without locks).
#include <juce_audio_basics/juce_audio_basics.h>
#include "engine/Graph.h"
#include "engine/Handoff.h"
#include "Transport.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <vector>

struct MidiNote
{
    double beat = 0, length = 0.25;   // in the clip's own time, beats
    int note = 60, channel = 1;
    float velocity = 0.8f;            // 0..1
};

// anything that is not a note (sustain pedal, controllers, pitch bend), played at its beat
struct MidiEvent
{
    double beat = 0;
    std::array<juce::uint8, 3> bytes {};
    int size = 0;
};

struct MidiClip
{
    static uint64_t nextId() { static std::atomic<uint64_t> n { 1 }; return n.fetch_add (1); }
    uint64_t id = nextId();                     // kept through edits, so an open editor follows its clip
    juce::String name;
    double start = 0, offset = 0, length = 4;   // beats on the reel, beats into its notes, beats long
    std::vector<MidiNote> notes;                // sorted by beat
    std::vector<MidiEvent> events;              // sorted by beat
    std::atomic<bool> muted { false };

    double end() const { return start + length; }

    std::shared_ptr<MidiClip> copy() const
    {
        auto c = std::make_shared<MidiClip>();
        c->id = id; c->name = name; c->start = start; c->offset = offset; c->length = length;
        c->notes = notes; c->events = events; c->muted = muted.load();
        return c;
    }
    // Join: one clip from the first part's start to the last part's end, holding what each part plays (notes and
    // controllers outside a part's window stay behind, notes are cut at its end). A muted part brings nothing unless
    // every part is muted. Named after the earliest part.
    static std::shared_ptr<MidiClip> join (const std::vector<const MidiClip*>& parts)
    {
        auto j = std::make_shared<MidiClip>();
        if (parts.empty()) return j;
        const MidiClip* first = parts.front();
        double b0 = 1e18, b1 = 0;
        bool allMuted = true;
        for (auto* c : parts)
        {
            if (c->start < first->start) first = c;
            b0 = std::min (b0, c->start); b1 = std::max (b1, c->end());
            allMuted = allMuted && c->muted.load();
        }
        j->name = first->name.isNotEmpty() ? first->name : juce::String ("Joined");
        j->start = b0; j->offset = 0; j->length = b1 - b0; j->muted = allMuted;
        for (auto* c : parts)
        {
            if (c->muted.load() && ! allMuted) continue;
            const double shift = c->start - c->offset - b0;   // a part's own time to the joined clip's time
            for (auto n : c->notes)
            {
                if (n.beat < c->offset - 1.0e-9 || n.beat >= c->offset + c->length) continue;
                n.length = std::min (n.length, c->offset + c->length - n.beat);
                n.beat += shift;
                j->notes.push_back (n);
            }
            for (auto e : c->events)
            {
                if (e.beat < c->offset - 1.0e-9 || e.beat >= c->offset + c->length) continue;
                e.beat += shift;
                j->events.push_back (e);
            }
        }
        j->sort();
        return j;
    }

    void sort()
    {
        std::stable_sort (notes.begin(), notes.end(), [] (const MidiNote& a, const MidiNote& b) { return a.beat < b.beat; });
        std::stable_sort (events.begin(), events.end(), [] (const MidiEvent& a, const MidiEvent& b) { return a.beat < b.beat; });
    }
};

struct ClipList { std::vector<std::shared_ptr<MidiClip>> clips; };

class MidiTrack
{
public:
    using ClipPtr = std::shared_ptr<MidiClip>;

    MidiTrack (Transport& t, const std::atomic<double>& tempo) : transport (t), bpm (tempo) { slot.publish (std::make_shared<ClipList>()); }

    std::atomic<bool> armed { false };
    int laneHeight = 0;               // message thread: its lane's height on the Reel (0 = the normal one)
    juce::uint32 laneColour = 0;      // and its colour there (0 = none: the usual green)

    // ---- message thread ----
    const ClipList& list() const { return *slot.published(); }
    std::shared_ptr<ClipList> listPtr() const { return slot.published(); }
    std::function<void()> beforeChange;   // the deck's undo history takes a snapshot first
    bool hasClips() const { return ! list().clips.empty(); }
    void publish (std::shared_ptr<ClipList> l) { if (beforeChange) beforeChange(); slot.publish (std::move (l)); }

    // frees lists the audio thread is done with, posts a waiting one, and gathers notes being recorded
    void collect()
    {
        slot.collect();
        drain();
    }

    int indexOf (const MidiClip* c) const
    {
        auto& v = list().clips;
        for (size_t i = 0; i < v.size(); ++i) if (v[i].get() == c) return (int) i;
        return -1;
    }

    void replace (const MidiClip* old, std::vector<ClipPtr> with)
    {
        const int i = indexOf (old);
        if (i < 0) return;
        auto l = std::make_shared<ClipList> (list());
        l->clips.erase (l->clips.begin() + i);
        l->clips.insert (l->clips.begin() + i, with.begin(), with.end());
        publish (l);
    }
    void add (ClipPtr c)
    {
        auto l = std::make_shared<ClipList> (list());
        l->clips.push_back (std::move (c));
        publish (l);
    }
    void remove (const MidiClip* c) { replace (c, {}); }

    ClipPtr find (uint64_t id) const
    {
        for (auto& c : list().clips) if (c->id == id) return c;
        return nullptr;
    }

    // the clip and the beat where the reel position sits, or nullptr
    void split (const MidiClip* c, double at)
    {
        if (at <= c->start + 1.0 / 64 || at >= c->end() - 1.0 / 64) return;
        auto left = c->copy(), right = c->copy();
        left->length = at - c->start;
        right->id = MidiClip::nextId();
        right->start = at; right->offset = c->offset + (at - c->start); right->length = c->end() - at;
        replace (c, { left, right });
    }

    // moves a clip in time, and to another track if to is not this one
    void move (const MidiClip* c, double newStart, MidiTrack& to)
    {
        auto m = c->copy();
        m->start = std::max (0.0, newStart);
        if (&to == this) { replace (c, { m }); return; }
        remove (c);
        to.add (m);
    }

    // new edges on the reel, in beats; the left edge cannot go before the clip's own time 0
    void trim (const MidiClip* c, double newStart, double newEnd)
    {
        auto m = c->copy();
        const double zero = c->start - c->offset;   // where the clip's own beat 0 sits on the reel
        newStart = std::clamp (newStart, std::max (0.0, zero), c->end() - 1.0 / 16);
        newEnd = std::max (newEnd, newStart + 1.0 / 16);
        m->start = newStart; m->offset = newStart - zero; m->length = newEnd - newStart;
        replace (c, { m });
    }

    double lastBeat() const
    {
        double e = 0;
        for (auto& c : list().clips) e = std::max (e, c->end());
        return e;
    }

    // ---- recording (message thread). The audio thread notes where recording began and queues what it hears. ----
    void beginRecording() { recording.clear(); recStart.store (-1); }

    // after the audio thread has let go: turns what was played into a clip; returns it (nullptr if nothing was played)
    ClipPtr finishRecording (int64_t stopAt, const juce::String& name)
    {
        drain();
        const int64_t from = recStart.exchange (-1);
        if (from < 0 || recording.empty()) { recording.clear(); return nullptr; }
        const double k = beatsPerSample();
        auto c = std::make_shared<MidiClip>();
        c->name = name;
        c->start = (double) from * k;
        c->offset = 0;
        c->length = std::max (1.0, std::ceil ((double) (stopAt - from) * k));   // whole beats
        std::array<std::array<int, 128>, 16> open {};                         // index of the note sounding + 1
        for (auto& e : recording)
        {
            const auto m = juce::MidiMessage (e.bytes.data(), e.size, 0.0);
            const double b = (double) (e.pos - from) * k;
            const int ch = juce::jlimit (1, 16, m.getChannel());
            if (m.isNoteOn())
            {
                auto& slotIx = open[(size_t) ch - 1][(size_t) m.getNoteNumber()];
                if (slotIx > 0) c->notes[(size_t) slotIx - 1].length = std::max (1.0 / 128, b - c->notes[(size_t) slotIx - 1].beat);
                c->notes.push_back ({ b, 0, m.getNoteNumber(), ch, m.getFloatVelocity() });
                slotIx = (int) c->notes.size();
            }
            else if (m.isNoteOff())
            {
                auto& slotIx = open[(size_t) ch - 1][(size_t) m.getNoteNumber()];
                if (slotIx > 0) c->notes[(size_t) slotIx - 1].length = std::max (1.0 / 128, b - c->notes[(size_t) slotIx - 1].beat);
                slotIx = 0;
            }
            else if (! m.isAllNotesOff() && ! m.isMidiClock() && ! m.isActiveSense())
            {
                MidiEvent ev; ev.beat = b; ev.bytes = e.bytes; ev.size = e.size;
                c->events.push_back (ev);
            }
        }
        for (auto& chn : open)                      // still held at stop: they end there
            for (int ix : chn)
                if (ix > 0) c->notes[(size_t) ix - 1].length = std::max (1.0 / 128, c->length - c->notes[(size_t) ix - 1].beat);
        recording.clear();
        if (c->notes.empty() && c->events.empty()) return nullptr;
        c->sort();
        return c;
    }

    double beatsPerSample() const { return std::clamp (bpm.load(), 20.0, 400.0) / 60.0 / std::max (1.0, transport.sampleRate.load()); }

    // ---- audio thread: adds the clips' notes for this block to events (which holds the live notes) ----
    void render (juce::MidiBuffer& events, int n)
    {
        auto* l = slot.current();
        const int st = transport.state.load();
        const int64_t pos = transport.position.load();
        const bool arm = armed.load();

        // recording: queue what is played live, with its place on the reel
        if (st == Transport::recording && arm)
        {
            if (recStart.load() < 0) recStart.store (pos);
            for (const auto meta : events)
            {
                if (meta.numBytes > 3) continue;
                Rec r; r.pos = pos + meta.samplePosition; r.size = meta.numBytes;
                std::memcpy (r.bytes.data(), meta.data, (size_t) meta.numBytes);
                push (r);
            }
        }

        const bool play = st != Transport::stopped && ! (st == Transport::recording && arm) && l != nullptr;
        if (! play || pos != expected) silence (events);   // stopped, or the tape jumped: let go of what was sounding
        if (! play) { expected = -1; return; }
        expected = pos + n;

        const double k = beatsPerSample();
        const double b0 = (double) pos * k, b1 = (double) (pos + n) * k;
        auto at = [&] (double beat) { return std::clamp ((int) std::floor ((beat - b0) / k), 0, n - 1); };
        for (auto& cp : l->clips)
        {
            const MidiClip& c = *cp;
            if (c.muted.load() || c.end() <= b0 || c.start >= b1) continue;
            const double shift = c.start - c.offset;   // reel beat = clip beat + shift
            const double from = c.offset, to = c.offset + c.length;
            for (auto& nt : c.notes)
            {
                if (nt.beat >= to) break;
                if (nt.beat < from) continue;
                const double on = nt.beat + shift, off = std::min (nt.beat + nt.length + shift, c.end());
                if (on >= b1) break;
                auto& count = sounding[(size_t) nt.channel - 1][(size_t) nt.note];
                int onAt = -1;
                if (on >= b0)
                {
                    onAt = at (on);
                    events.addEvent (juce::MidiMessage::noteOn (nt.channel, nt.note, juce::jlimit (0.01f, 1.0f, nt.velocity)), onAt);
                    ++count;
                }
                if (off >= b0 && off < b1 && count > 0)
                {
                    int offAt = at (off);
                    if (onAt >= 0 && offAt <= onAt) offAt = std::min (n - 1, onAt + 1);
                    events.addEvent (juce::MidiMessage::noteOff (nt.channel, nt.note), offAt);
                    --count;
                }
            }
            for (auto& ev : c.events)
            {
                if (ev.beat >= to) break;
                if (ev.beat < from) continue;
                const double b = ev.beat + shift;
                if (b >= b1) break;
                if (b >= b0) events.addEvent (ev.bytes.data(), ev.size, at (b));
            }
        }
    }

private:
    struct Rec { int64_t pos = 0; std::array<juce::uint8, 3> bytes {}; int size = 0; };

    Transport& transport;
    const std::atomic<double>& bpm;
    mdaw::Handoff<ClipList> slot;
    std::array<std::array<juce::uint8, 128>, 16> sounding {};   // audio thread
    int64_t expected = -1;                                       // audio thread: where the next block should start
    std::atomic<int64_t> recStart { -1 };

    static constexpr int kFifo = 1 << 14;
    juce::AbstractFifo fifo { kFifo };
    std::vector<Rec> ring = std::vector<Rec> ((size_t) kFifo);
    std::vector<Rec> recording;                                  // message thread

    void push (const Rec& r)
    {
        const auto w = fifo.write (1);
        if (w.blockSize1 > 0) ring[(size_t) w.startIndex1] = r;
    }
    void drain()
    {
        const auto rd = fifo.read (fifo.getNumReady());
        for (int i = 0; i < rd.blockSize1; ++i) recording.push_back (ring[(size_t) (rd.startIndex1 + i)]);
        for (int i = 0; i < rd.blockSize2; ++i) recording.push_back (ring[(size_t) (rd.startIndex2 + i)]);
    }
    void silence (juce::MidiBuffer& events)
    {
        for (int ch = 0; ch < 16; ++ch)
            for (int nn = 0; nn < 128; ++nn)
                for (auto& c = sounding[(size_t) ch][(size_t) nn]; c > 0; --c)
                    events.addEvent (juce::MidiMessage::noteOff (ch + 1, nn), 0);
    }
};

// ---- MIDI files ----
namespace midifile
{
    // every track of a .mid file merged into one clip, in beats; nullptr if it has no notes
    inline std::shared_ptr<MidiClip> read (const juce::File& f)
    {
        juce::FileInputStream in (f);
        juce::MidiFile mf;
        if (! in.openedOk() || ! mf.readFrom (in)) return nullptr;
        const int tpq = mf.getTimeFormat();
        if (tpq <= 0) return nullptr;   // SMPTE time: not supported
        auto c = std::make_shared<MidiClip>();
        c->name = f.getFileNameWithoutExtension();
        double last = 0;
        for (int t = 0; t < mf.getNumTracks(); ++t)
        {
            juce::MidiMessageSequence seq (*mf.getTrack (t));
            seq.updateMatchedPairs();
            for (int i = 0; i < seq.getNumEvents(); ++i)
            {
                auto* e = seq.getEventPointer (i);
                const auto& m = e->message;
                const double b = m.getTimeStamp() / tpq;
                if (m.isNoteOn())
                {
                    const double off = e->noteOffObject != nullptr ? e->noteOffObject->message.getTimeStamp() / tpq : b + 0.25;
                    c->notes.push_back ({ b, std::max (1.0 / 128, off - b), m.getNoteNumber(), m.getChannel(), m.getFloatVelocity() });
                    last = std::max (last, off);
                }
                else if (! m.isNoteOff() && ! m.isMetaEvent() && ! m.isSysEx() && m.getRawDataSize() <= 3)
                {
                    MidiEvent ev; ev.beat = b; ev.size = m.getRawDataSize();
                    std::memcpy (ev.bytes.data(), m.getRawData(), (size_t) ev.size);
                    c->events.push_back (ev);
                }
            }
        }
        if (c->notes.empty()) return nullptr;
        c->length = std::max (4.0, std::ceil (last / 4.0) * 4.0);   // whole 4/4 bars
        c->sort();
        return c;
    }

    // the notes the clip plays, from its left edge, at the given tempo
    inline bool write (const MidiClip& c, const juce::File& f, double bpm)
    {
        constexpr int tpq = 960;
        juce::MidiMessageSequence seq;
        auto tempo = juce::MidiMessage::tempoMetaEvent ((int) std::lround (60000000.0 / bpm));
        tempo.setTimeStamp (0); seq.addEvent (tempo);
        const double from = c.offset, to = c.offset + c.length;
        for (auto& n : c.notes)
        {
            if (n.beat < from || n.beat >= to) continue;
            const double on = n.beat - from, off = std::min (n.beat + n.length, to) - from;
            seq.addEvent (juce::MidiMessage::noteOn (n.channel, n.note, n.velocity).withTimeStamp (on * tpq));
            seq.addEvent (juce::MidiMessage::noteOff (n.channel, n.note).withTimeStamp (off * tpq));
        }
        for (auto& e : c.events)
            if (e.beat >= from && e.beat < to)
                seq.addEvent (juce::MidiMessage (e.bytes.data(), e.size, (e.beat - from) * tpq));
        seq.sort();
        seq.updateMatchedPairs();
        juce::MidiFile mf;
        mf.setTicksPerQuarterNote (tpq);
        mf.addTrack (seq);
        f.deleteFile();
        juce::FileOutputStream out (f);
        return out.openedOk() && mf.writeTo (out);
    }
}

namespace midifile
{
    // the whole song as one type 1 .mid file: a tempo track, then one named track per instrument track with every
    // clip that is not muted at its place on the reel (beat 0 = the head of the song). False if it can't be written.
    struct SongTrack { juce::String name; std::shared_ptr<ClipList> clips; };
    inline bool writeSong (const std::vector<SongTrack>& tracks, const juce::File& f, double bpm, int num, int den)
    {
        constexpr int tpq = 960;
        juce::MidiFile mf;
        mf.setTicksPerQuarterNote (tpq);
        {
            juce::MidiMessageSequence meta;
            meta.addEvent (juce::MidiMessage::tempoMetaEvent ((int) std::lround (60000000.0 / std::clamp (bpm, 20.0, 400.0))).withTimeStamp (0));
            meta.addEvent (juce::MidiMessage::timeSignatureMetaEvent (std::max (1, num), std::max (1, den)).withTimeStamp (0));
            meta.addEvent (juce::MidiMessage::endOfTrack().withTimeStamp (0));
            mf.addTrack (meta);
        }
        for (auto& t : tracks)
        {
            juce::MidiMessageSequence seq;
            seq.addEvent (juce::MidiMessage::textMetaEvent (3, t.name).withTimeStamp (0));   // the track's name
            if (t.clips != nullptr)
                for (auto& c : t.clips->clips)
                {
                    if (c->muted.load()) continue;
                    const double from = c->offset, to = c->offset + c->length;
                    auto at = [&] (double beat) { return (c->start + beat - from) * tpq; };
                    for (auto& n : c->notes)
                    {
                        if (n.beat < from || n.beat >= to) continue;
                        seq.addEvent (juce::MidiMessage::noteOn (n.channel, n.note, n.velocity).withTimeStamp (at (n.beat)));
                        seq.addEvent (juce::MidiMessage::noteOff (n.channel, n.note).withTimeStamp (at (std::min (n.beat + n.length, to))));
                    }
                    for (auto& e : c->events)
                        if (e.beat >= from && e.beat < to)
                            seq.addEvent (juce::MidiMessage (e.bytes.data(), e.size, at (e.beat)));
                }
            seq.sort();
            seq.updateMatchedPairs();
            mf.addTrack (seq);
        }
        f.deleteFile();
        juce::FileOutputStream out (f);
        return out.openedOk() && mf.writeTo (out);
    }
}

// ---- sessions: a clip as <Clip name start offset length muted> with its notes as text, one "beat length note
// channel velocity" per line, and other events as "beat hex-bytes" ----
namespace midixml
{
    inline void save (const MidiClip& c, juce::XmlElement& parent)
    {
        auto* x = parent.createNewChildElement ("Clip");
        x->setAttribute ("name", c.name);
        x->setAttribute ("start", c.start); x->setAttribute ("offset", c.offset); x->setAttribute ("length", c.length);
        x->setAttribute ("muted", c.muted.load());
        juce::String notes, events;
        for (auto& n : c.notes)
            notes << juce::String (n.beat, 6) << " " << juce::String (n.length, 6) << " " << n.note << " " << n.channel << " " << juce::String (n.velocity, 4) << "\n";
        for (auto& e : c.events)
            events << juce::String (e.beat, 6) << " " << juce::String::toHexString (e.bytes.data(), e.size, 0) << "\n";
        x->createNewChildElement ("Notes")->addTextElement (notes);
        if (events.isNotEmpty()) x->createNewChildElement ("Events")->addTextElement (events);
    }

    inline std::shared_ptr<MidiClip> load (const juce::XmlElement& x)
    {
        auto c = std::make_shared<MidiClip>();
        c->name = x.getStringAttribute ("name");
        c->start = x.getDoubleAttribute ("start"); c->offset = x.getDoubleAttribute ("offset");
        c->length = std::max (1.0 / 16, x.getDoubleAttribute ("length", 4));
        c->muted = x.getBoolAttribute ("muted");
        juce::StringArray lines;
        if (auto* nx = x.getChildByName ("Notes")) lines.addLines (nx->getAllSubText());
        for (auto& l : lines)
        {
            juce::StringArray f; f.addTokens (l, " ", "");
            f.removeEmptyStrings();
            if (f.size() < 5) continue;
            c->notes.push_back ({ f[0].getDoubleValue(), std::max (1.0 / 128, f[1].getDoubleValue()), juce::jlimit (0, 127, f[2].getIntValue()),
                                  juce::jlimit (1, 16, f[3].getIntValue()), juce::jlimit (0.0f, 1.0f, f[4].getFloatValue()) });
        }
        lines.clear();
        if (auto* ex = x.getChildByName ("Events")) lines.addLines (ex->getAllSubText());
        for (auto& l : lines)
        {
            juce::StringArray f; f.addTokens (l, " ", "");
            f.removeEmptyStrings();
            if (f.size() < 2) continue;
            juce::MemoryBlock mb; mb.loadFromHexString (f[1]);
            if (mb.getSize() == 0 || mb.getSize() > 3) continue;
            MidiEvent e; e.beat = f[0].getDoubleValue(); e.size = (int) mb.getSize();
            std::memcpy (e.bytes.data(), mb.getData(), mb.getSize());
            c->events.push_back (e);
        }
        c->sort();
        return c;
    }
}
