#pragma once

// The tape machine (phase 1 version: a clean multitrack, no tape sound yet).
//
// Each console channel has a TapeTrack between its input and the channel strip, as on an in-line console:
//   In n  >  Tape n  >  Channel n      (all normalled on the patchbay)
//   stopped, or a track with nothing recorded:  the input passes straight through (you hear yourself)
//   playing, track not armed:                   the track plays its takes
//   recording, track armed:                     the input is recorded to a WAV file and passes through
// Takes are kept, never overwritten: a punch-in is a new take laid over the older ones for its length only.
//
// The audio thread never opens, writes or deletes files: recording goes through a background writer
// (ThreadedWriter), playback through a read-ahead reader (BufferingAudioReader), and lists of takes are swapped in
// without locks and freed on the message thread.
#include <juce_audio_formats/juce_audio_formats.h>
#include "engine/Graph.h"

#include <cstring>

struct Transport
{
    enum State { stopped = 0, playing = 1, recording = 2 };
    std::atomic<int> state { stopped };
    std::atomic<int64_t> position { 0 };     // samples from the start of the reel
    std::atomic<uint32_t> blocks { 0 };      // audio blocks processed, for hand-shakes with the message thread
    std::atomic<double> sampleRate { 48000.0 };

    // audio thread, after the engine has run the block
    void advance (int n)
    {
        if (state.load() != stopped) position.fetch_add (n);
        blocks.fetch_add (1);
    }
};

struct Take
{
    juce::File file;
    int64_t start = 0, length = 0;
    std::unique_ptr<juce::AudioFormatReader> reader;
};

struct TakeList
{
    std::vector<std::shared_ptr<Take>> takes;   // oldest first: later takes play over earlier ones
};

class TapeTrack final : public mdaw::Processor
{
public:
    explicit TapeTrack (Transport& t) : transport (t) {}
    ~TapeTrack() override { delete pending.exchange (nullptr); delete retired.exchange (nullptr); delete active; }

    std::atomic<bool> armed { false };
    std::atomic<juce::AudioFormatWriter::ThreadedWriter*> writer { nullptr };   // set while recording
    int64_t recordStart = 0;                                                     // message thread

    // message thread: the takes as the audio thread will see them
    std::shared_ptr<TakeList> takes = std::make_shared<TakeList>();
    bool hasTakes() const { return ! takes->takes.empty(); }

    // message thread: hand a new list of takes to the audio thread (retried by collect() if one is still on its way)
    void publish (std::shared_ptr<TakeList> list)
    {
        takes = std::move (list);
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

    void process (const mdaw::StereoBuf* in, mdaw::StereoBuf* out, int n) override
    {
        if (retired.load() == nullptr)
            if (auto* p = pending.exchange (nullptr)) { retired.store (active); active = p; }

        const int st = transport.state.load();
        const int64_t pos = transport.position.load();
        const bool arm = armed.load();

        if (st == Transport::recording && arm)
        {
            if (auto* w = writer.load())
            {
                const float* ch[1] = { in[0].l };
                w->write (ch, n);
            }
            pass (in, out, n);
            return;
        }

        if (st == Transport::stopped || arm || active == nullptr || active->list->takes.empty())
        {
            pass (in, out, n);
            return;
        }

        // playing: tape only, silence where nothing was recorded
        std::memset (out[0].l, 0, sizeof (float) * (size_t) n);
        for (auto& t : active->list->takes)
        {
            const int64_t a = std::max (pos, t->start), b = std::min (pos + n, t->start + t->length);
            if (b <= a || t->reader == nullptr) continue;
            float* dest[1] = { out[0].l + (a - pos) };
            t->reader->read (dest, 1, a - t->start, (int) (b - a));
        }
        std::memcpy (out[0].r, out[0].l, sizeof (float) * (size_t) n);
    }

private:
    struct Snapshot { std::shared_ptr<TakeList> list; };
    Transport& transport;
    Snapshot* active = nullptr;                      // audio thread
    std::atomic<Snapshot*> pending { nullptr }, retired { nullptr };
    bool waiting = false;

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
    ~TapeDeck() { stop(); tracks.clear(); io.stopThread (2000); }

    // the console tells the deck which tracks it has, in order, and what to call them
    struct TrackRef { TapeTrack* track; std::string name; };
    void setTracks (std::vector<TrackRef> t) { tracks = std::move (t); }

    juce::File reelFolder() const { return folder; }

    bool isRecording() const { return transport.state.load() == Transport::recording; }
    bool isRolling() const   { return transport.state.load() != Transport::stopped; }

    void play() { if (! isRolling()) transport.state = Transport::playing; }

    // starts recording every armed track from where the tape is (punch in when already playing)
    bool record()
    {
        if (isRecording()) return true;
        int armedCount = 0;
        for (auto& t : tracks) if (t.track->armed.load()) ++armedCount;
        if (armedCount == 0) return false;

        ensureFolder();
        const double sr = transport.sampleRate.load();
        const int64_t start = transport.position.load();
        for (auto& t : tracks)
        {
            if (! t.track->armed.load()) continue;
            auto file = nextTakeFile (t.name);
            std::unique_ptr<juce::OutputStream> stream (file.createOutputStream().release());
            if (stream == nullptr) continue;
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (stream.get(), sr, 1, 32, {}, 0));
            if (w == nullptr) continue;
            stream.release();   // the writer owns it now
            t.track->recordStart = start;
            files[t.track] = file;
            t.track->writer.store (new juce::AudioFormatWriter::ThreadedWriter (w.release(), io, 1 << 17));
        }
        transport.state = Transport::recording;
        return true;
    }

    void stop()
    {
        const bool wasRecording = isRecording();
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
            addTake (*track, files[track], track->recordStart);
        }
    }

    void returnToZero() { if (! isRecording()) transport.position = 0; }
    void nudge (double seconds)
    {
        if (isRecording()) return;
        const auto p = transport.position.load() + (int64_t) (seconds * transport.sampleRate.load());
        transport.position = std::max<int64_t> (0, p);
    }

    double seconds() const { return (double) transport.position.load() / transport.sampleRate.load(); }

    void collect() { for (auto& t : tracks) t.track->collect(); }

private:
    juce::TimeSliceThread io { "Tape I/O" };
    std::vector<TrackRef> tracks;
    std::map<TapeTrack*, juce::File> files;
    juce::File folder;

    void ensureFolder()
    {
        if (folder != juce::File()) return;
        const auto root = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Modular DAW").getChildFile ("Sessions");
        folder = root.getChildFile (juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S")).getChildFile ("Reel 1");
        folder.createDirectory();
    }

    juce::File nextTakeFile (const std::string& name) const
    {
        const auto base = juce::File::createLegalFileName (juce::String (name));
        for (int k = 1;; ++k)
        {
            auto f = folder.getChildFile (base + " take " + juce::String (k) + ".wav");
            if (! f.exists()) return f;
        }
    }

    void waitForAudio()
    {
        const auto b0 = transport.blocks.load();
        for (int i = 0; i < 200 && transport.blocks.load() - b0 < 2; ++i) juce::Thread::sleep (1);
    }

    void addTake (TapeTrack& track, const juce::File& file, int64_t start)
    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> r (wav.createReaderFor (file.createInputStream().release(), true));
        if (r == nullptr || r->lengthInSamples <= 0) return;
        auto take = std::make_shared<Take>();
        take->file = file; take->start = start; take->length = r->lengthInSamples;
        auto* buffered = new juce::BufferingAudioReader (r.release(), io, (int) (4 * transport.sampleRate.load()));
        buffered->setReadTimeout (0);
        take->reader.reset (buffered);
        auto list = std::make_shared<TakeList> (*track.takes);
        list->takes.push_back (take);
        track.publish (list);
    }
};
