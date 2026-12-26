#pragma once

// An instrument track's source: a VST3 instrument played from MIDI (a keyboard, or the on-screen keys). Notes arrive on
// the MIDI thread into a collector; each audio block takes the notes for that block and the instrument renders them.
#include <juce_audio_devices/juce_audio_devices.h>
#include "InsertRack.h"
#include "MidiTrack.h"

class InstrumentNode final : public mdaw::Processor
{
public:
    explicit InstrumentNode (Transport& t) : midi (t, HostPlayHead::get().bpm) { slot.publish (std::make_shared<Holder>()); }

    MidiTrack midi;   // its clips on the reel

    std::atomic<bool> listening { true };   // takes notes from the keyboard

    // message thread
    std::shared_ptr<Vst3Unit> unit() const { return slot.published()->unit; }
    // the session's instrument when it is not on this computer: kept (message thread) so saving again loses nothing
    std::shared_ptr<const juce::XmlElement> missingPlugin;
    void setUnit (std::shared_ptr<Vst3Unit> u)
    {
        if (u != nullptr) u->prepare (sr, block);
        slot.publish (std::make_shared<Holder> (Holder { std::move (u) }));
    }
    void collect() { slot.collect(); }   // (the deck collects the MIDI track)
    double sampleRate() const { return sr; }
    int blockSize() const { return block; }

    // MIDI thread or message thread
    void addMessage (const juce::MidiMessage& m)
    {
        if (! listening.load() && ! (m.isNoteOff() || m.isAllNotesOff())) return;
        auto msg = m;
        if (msg.getTimeStamp() <= 0.0) msg.setTimeStamp (juce::Time::getMillisecondCounterHiRes() * 0.001);
        collector.addMessageToQueue (msg);
    }

    // the piano roll's notes as you draw them: heard even when the track is not taking notes from the keyboard
    void audition (const juce::MidiMessage& m)
    {
        auto msg = m;
        msg.setTimeStamp (juce::Time::getMillisecondCounterHiRes() * 0.001);
        collector.addMessageToQueue (msg);
    }

    int numInputs() const override { return 1; }
    int latencySamples() const override
    {
        auto u = unit();
        return u != nullptr ? u->latency() : 0;
    }

    void prepare (double sampleRate, int maxBlock) override
    {
        sr = sampleRate; block = maxBlock;
        collector.reset (sr);
        if (auto u = unit()) u->prepare (sr, block);
    }

    void process (const mdaw::StereoBuf*, mdaw::StereoBuf* out, int n) override
    {
        events.clear();
        collector.removeNextBlockOfMessages (events, n);
        midi.render (events, n);   // the reel's clips with the tape, and recording when armed
        std::memset (out[0].l, 0, sizeof (float) * (size_t) n);
        std::memset (out[0].r, 0, sizeof (float) * (size_t) n);
        if (auto* h = slot.current())
            if (h->unit != nullptr) h->unit->process (out[0].l, out[0].r, n, events);
    }

private:
    struct Holder { std::shared_ptr<Vst3Unit> unit; };
    mdaw::Handoff<Holder> slot;
    juce::MidiMessageCollector collector;
    juce::MidiBuffer events;
    double sr = 48000.0;
    int block = mdaw::kMaxBlock;
};
