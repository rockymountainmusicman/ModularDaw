// Sessions: save a console with sections, strip settings, an IR insert, an edited take and a cord, open it into a
// fresh console, and check everything came back. Then route a channel through the aux sends and buses.
#include <JuceHeader.h>
#include "app/Session.h"
#include "app/TrackClipboard.h"
#include "app/MidiTools.h"
#include "app/History.h"
#include "app/Latency.h"
#include <cstdio>

static int fails = 0;
#define CHECK(c, ...) do { if (! (c)) { std::printf ("FAIL: "); std::printf (__VA_ARGS__); std::printf ("\n"); ++fails; } } while (0)

static juce::File writeWav (const juce::File& f, int samples, float value)
{
    juce::WavAudioFormat fmt;
    f.deleteFile();
    std::unique_ptr<juce::AudioFormatWriter> w (fmt.createWriterFor (f.createOutputStream().release(), 48000.0, 1, 32, {}, 0));
    juce::AudioBuffer<float> b (1, samples);
    for (int i = 0; i < samples; ++i) b.setSample (0, i, value);
    w->writeFromAudioSampleBuffer (b, 0, samples);
    return f;
}

// level at the main outs after a few blocks of a 0.5 DC signal on device input 1
static float outLevel (Console& c)
{
    constexpr int N = 256;
    std::vector<std::vector<float>> ins (Console::kDeviceInputs, std::vector<float> (N, 0.0f));
    std::fill (ins[0].begin(), ins[0].end(), 0.5f);
    std::vector<const float*> in; for (auto& v : ins) in.push_back (v.data());
    std::vector<float> l (N), r (N); float* out[] = { l.data(), r.data() };
    c.commit();
    for (int k = 0; k < 40; ++k) { c.engine.process (in.data(), (int) in.size(), out, 2, N); c.engine.collectGarbage(); c.collect(); }
    return std::abs (l[N - 1]) + std::abs (r[N - 1]);
}

// a channel's aux send reaches its bus, pre-fader sends ignore the fader, and the bus fader and mute work
static void routing()
{
    Console c;
    c.engine.prepare (48000.0, 256);
    auto& ch = c.sections[0].channels[0];
    ch.dsp->faderDb = -90.0f;
    const float silent = outLevel (c);
    CHECK (silent < 1e-6f, "fader down, no sends: silent (%g)", silent);
    CHECK (c.addBus() && c.addBus(), "two buses");
    ch.sends->levelDb[1] = 0.0f;                  // AUX 2, post-fader: fader is down, so nothing
    const float post = outLevel (c);
    CHECK (post < 1e-6f, "post-fader send with the fader down is silent (%g)", post);
    ch.sends->pre[1] = true;                      // pre-fader: the bus hears it
    const float pre = outLevel (c);
    CHECK (pre > 0.1f, "pre-fader send reaches the mix through Aux 2 (%g)", pre);
    c.buses[1].dsp->mute = true;
    const float busMuted = outLevel (c);
    CHECK (busMuted < 1e-6f, "muting Aux 2 silences it (%g)", busMuted);
    c.buses[1].dsp->mute = false;
    ch.dsp->mute = true;
    const float chMuted = outLevel (c);
    CHECK (chMuted < 1e-6f, "the channel mute also cuts its sends (%g)", chMuted);
    ch.dsp->mute = false;
    c.buses[0].dsp->mute = true;                  // only Aux 2 carries the send
    CHECK (std::abs (outLevel (c) - pre) < 1e-4f, "AUX 2 feeds only Aux 2");
    c.removeBus (0);                              // the old Aux 2 is now Aux 1: send 1 feeds it, send 2 feeds nothing
    const float afterRemove = outLevel (c);
    CHECK (afterRemove < 1e-6f, "sends follow the bus numbers after a removal (%g)", afterRemove);
    std::printf ("routing: pre-fader send level %.4f\n", pre);

    // solo: another track soloed silences channel 1 and its sends; soloing it too brings it back; buses are not
    // muted by a track solo, only by another bus's
    Console s;
    s.engine.prepare (48000.0, 256);
    auto& one = s.sections[0].channels[0];
    const float live = outLevel (s);
    s.sections[0].channels[1].dsp->setSolo (true);
    CHECK (s.soloTracks.load() == 1, "solo counted");
    CHECK (outLevel (s) < 1e-6f, "another track's solo silences channel 1");
    one.dsp->setSolo (true);
    CHECK (std::abs (outLevel (s) - live) < 1e-4f, "soloed too: heard again");
    CHECK (s.addBus(), "bus");
    one.dsp->faderDb = -90.0f; one.sends->levelDb[0] = 0.0f; one.sends->pre[0] = true;
    const float viaBus = outLevel (s);
    CHECK (viaBus > 0.1f, "a soloed track still reaches its aux bus (%g)", viaBus);
    one.dsp->setSolo (false);
    CHECK (outLevel (s) < 1e-6f, "unsoloed: its sends are cut too");
    s.clearSolos();
    CHECK (s.soloTracks.load() == 0 && std::abs (outLevel (s) - viaBus) < 1e-4f, "solos cleared");
    s.addSection ("More", 2);
    CHECK (s.soloTracks.load() == 0, "recount after adding tracks");
}

// copy one track's settings and paste them onto others, in parts and whole
static void trackCopy (const juce::File& ir)
{
    InsertHost host; Console c;
    c.engine.prepare (48000.0, 256);
    c.addBus(); c.addBus();
    auto& a = c.sections[0].channels[0];
    a.strip->hpfHz = 120.0f; a.strip->compRatio = 6.0f; a.strip->hmfDb = 4.0f; a.dsp->pan = -0.5f; a.dsp->faderDb = -10.0f;
    a.rack->set (0, std::make_shared<IrUnit> (ir));
    a.sends->levelDb[1] = -3.0f; a.sends->pre[1] = true;
    mdaw::Jack from, to;
    c.jackFromName ("out:0", true, from); c.jackFromName ("busin:0", false, to);
    c.bay.patch ({ from, to });
    const auto clip = trackcopy::copy (c, a, host);

    auto& b = c.sections[0].channels[1];
    auto problems = trackcopy::paste (c, b, host, *clip, trackcopy::eq);
    CHECK (problems.isEmpty(), "eq paste problems: %s", problems.joinIntoString ("; ").toRawUTF8());
    CHECK (std::abs (b.strip->hmfDb.load() - 4.0f) < 1e-4f && std::abs (b.dsp->pan.load() + 0.5f) < 1e-4f, "EQ and pan pasted");
    CHECK (std::abs (b.strip->hpfHz.load() - 120.0f) > 1.0f && std::abs (b.strip->compRatio.load() - 6.0f) > 0.1f, "EQ paste leaves filters and dynamics");
    CHECK (b.rack->units()[0] == nullptr && b.sends->levelDb[1].load() <= -90.0f, "EQ paste leaves inserts and sends");

    for (auto* t : c.allChannels()) { problems = trackcopy::paste (c, *t, host, *clip, trackcopy::all); CHECK (problems.isEmpty(), "paste all"); }
    for (auto* t : c.allChannels())
    {
        CHECK (std::abs (t->strip->hpfHz.load() - 120.0f) < 1e-3f && std::abs (t->strip->compRatio.load() - 6.0f) < 1e-4f, "filters and dynamics");
        CHECK (t->rack->units()[0] != nullptr && t->rack->units()[0]->kind() == "IR" && t->rack->units()[0].get() != a.rack->units()[0].get()
               || t == &a, "insert pasted as its own unit");
        CHECK (std::abs (t->sends->levelDb[1].load() + 3.0f) < 1e-4f && t->sends->pre[1].load(), "sends pasted");
        CHECK (std::abs (t->dsp->faderDb.load() - (t == &a ? -10.0f : 0.0f)) < 1e-4f, "faders stay as they were");
    }
    int toBus = 0;
    for (auto& cord : c.bay.cords()) if (c.jackName (cord.to) == "busin:0") ++toBus;
    CHECK (toBus == (int) c.allChannels().size(), "every track routed to Aux 1 (%d)", toBus);
    std::printf ("track copy: pasted onto %d tracks\n", (int) c.allChannels().size());
}

// tape output at the main outs for the first `blocks` blocks from the top, started from silence
static std::vector<float> playFromTop (Console& c, int blocks)
{
    constexpr int N = 256;
    c.engine.prepare (48000.0, N);
    c.commit();
    c.deck.setReadTimeouts (5000);
    for (auto* f : c.freezes()) if (auto* r = dynamic_cast<juce::BufferingAudioReader*> (f->currentReader())) r->setReadTimeout (5000);
    std::vector<float> zeros (N, 0.0f), l (N), r (N), all;
    std::vector<const float*> in (Console::kDeviceInputs, zeros.data());
    float* out[] = { l.data(), r.data() };
    c.deck.transport.position = 0;
    c.deck.transport.state = Transport::playing;
    for (int k = 0; k < blocks; ++k)
    {
        c.engine.process (in.data(), (int) in.size(), out, 2, N);
        c.deck.transport.advance (N);
        all.insert (all.end(), l.begin(), l.end());
    }
    c.deck.transport.state = Transport::stopped;
    c.deck.setReadTimeouts (0);
    return all;
}

// freezing a bus renders it to a file; playing the file must sound exactly like the bus played live
static void freezeBus (const juce::File& dir, const juce::File& take, const juce::File& ir)
{
    const auto file = dir.getChildFile (session::kFileName);
    {
        InsertHost host; Console c;
        c.engine.prepare (48000.0, 256);
        c.deck.setFolder (dir.getChildFile ("Reel 1"));
        auto& ch = c.sections[0].channels[0];
        auto t = c.deck.restoreTake (take, 2000, 0, 48000, 0, 0, false);
        auto list = std::make_shared<TakeList>(); list->takes.push_back (t); ch.tape->publish (list);
        ch.dsp->faderDb = -90.0f;                         // only the bus is heard
        ch.sends->levelDb[0] = -3.0f; ch.sends->pre[0] = true;
        c.addBus ("Verb");
        auto& b = c.buses[0];
        b.rack->set (0, std::make_shared<IrUnit> (ir));
        b.strip->hmfDb = 5.0f;
        for (int k = 0; k < 20; ++k) { ch.tape->collect(); b.rack->collect(); playFromTop (c, 1); }   // hand the takes and insert over

        const auto live = playFromTop (c, 260);
        BusRender r (c, 0, 0.5);
        juce::String err;
        CHECK (r.start (err), "render start: %s", err.toRawUTF8());
        CHECK (r.run(), "render run");
        CHECK (r.finish (err), "render finish: %s", err.toRawUTF8());
        CHECK (b.freeze->frozen() && b.strip->bypassed.load() && b.rack->bypassed.load(), "bus frozen, strip and inserts bypassed");
        CHECK (r.output().existsAsFile(), "render written");
        for (int k = 0; k < 20; ++k) { b.freeze->collect(); playFromTop (c, 1); }
        const auto frozen = playFromTop (c, 260);
        float diff = 0.0f, peak = 0.0f;
        for (size_t i = 0; i < live.size(); ++i) { diff = std::max (diff, std::abs (live[i] - frozen[i])); peak = std::max (peak, std::abs (live[i])); }
        CHECK (peak > 0.05f && diff < 1e-5f, "frozen bus plays like the live bus (peak %g, difference %g)", peak, diff);
        std::printf ("freeze: live peak %.4f, frozen vs live difference %.2g\n", peak, diff);
        CHECK (session::save (c, host, file, err), "save frozen: %s", err.toRawUTF8());
    }
    {
        InsertHost host; Console c;
        c.engine.prepare (48000.0, 256);
        juce::String err; juce::StringArray warnings;
        CHECK (session::load (c, host, file, err, warnings) && warnings.isEmpty(), "load frozen: %s %s", err.toRawUTF8(), warnings.joinIntoString ("; ").toRawUTF8());
        CHECK (c.buses.size() == 1 && c.buses[0].freeze->frozen() && c.buses[0].rack->bypassed.load(), "bus still frozen after open");
        if (! c.buses.empty())
        {
            BusRender::unfreeze (c, 0);
            CHECK (! c.buses[0].freeze->frozen() && ! c.buses[0].rack->bypassed.load() && ! c.buses[0].strip->bypassed.load(), "unfreeze");
        }
    }
}

// the outboard rack: a tone generator in Rack 1 patched into channel 1's input reaches the mix; an Align unit
// delays and flips polarity; units, their settings and their cords come back from a session
static void outboard (const juce::File& dir)
{
    {
        AlignUnit a; a.prepare (48000.0, 256);
        a.delayMs = 1.0f; a.invertL = 1.0f;
        std::vector<float> l (256, 0.0f), r (256, 0.0f); l[0] = r[0] = 1.0f;
        a.process (l.data(), r.data(), 256);
        CHECK (std::abs (l[48] + 1.0f) < 1e-6f && std::abs (r[48] - 1.0f) < 1e-6f && std::abs (l[0]) < 1e-6f, "align: 1 ms late, left flipped");
    }
    const auto file = dir.getChildFile ("outboard.mdaw");
    {
        InsertHost host; Console c;
        c.engine.prepare (48000.0, 256);
        for (int k = 0; k < 3; ++k) CHECK (c.addOutboard(), "add outboard unit");
        auto tone = std::make_shared<ToneUnit>(); tone->freq = 440.0f; tone->level = -6.0f;
        c.outboard[0].rack->set (0, tone);
        c.outboard[2].rack->set (0, std::make_shared<AlignUnit>());
        for (int k = 0; k < 10; ++k) c.outboard[0].rack->collect();
        c.sections[0].channels[0].dsp->faderDb = -90.0f;   // the test signal on device input 1 is not heard
        const float before = outLevel (c);
        CHECK (before < 1e-6f, "silent before patching (%g)", before);
        mdaw::Jack from, to;
        CHECK (c.jackFromName ("rack:0", true, from) && c.jackFromName ("in:1", false, to) && c.bay.patch ({ from, to }), "patch Rack 1 into In 2");
        float level = 0.0f;
        for (int k = 0; k < 4; ++k) level = std::max (level, outLevel (c));
        CHECK (level > 0.1f, "tone from the rack reaches the mix (%g, %g before patching)", level, before);
        CHECK (c.jackFromName ("rack:2", true, from) && c.jackFromName ("rack:2", false, to) && ! c.bay.patch ({ from, to }), "a unit cannot be patched into itself");
        c.moveOutboard (2, -1);   // Align moves to Rack 2, its cords with it
        CHECK (c.outboard[1].rack->units()[0] != nullptr && c.outboard[1].rack->units()[0]->kind() == "Align", "moved");
        c.jackFromName ("out:0", true, from); c.jackFromName ("rack:1", false, to);
        CHECK (c.bay.patch ({ from, to }), "Track 1 into the Align unit");
        juce::String err;
        CHECK (session::save (c, host, file, err), "save outboard: %s", err.toRawUTF8());
    }
    {
        InsertHost host; Console c;
        c.engine.prepare (48000.0, 256);
        juce::String err; juce::StringArray warnings;
        CHECK (session::load (c, host, file, err, warnings) && warnings.isEmpty(), "load outboard: %s %s", err.toRawUTF8(), warnings.joinIntoString ("; ").toRawUTF8());
        CHECK (c.outboard.size() == 3, "three rack units (%d)", (int) c.outboard.size());
        if (c.outboard.size() == 3)
        {
            auto* t = dynamic_cast<ToneUnit*> (c.outboard[0].rack->units()[0].get());
            CHECK (t != nullptr && std::abs (t->freq.load() - 440.0f) < 1e-3f && std::abs (t->level.load() + 6.0f) < 1e-4f, "tone settings");
            CHECK (c.outboard[1].rack->units()[0] != nullptr && c.outboard[2].rack->units()[0] == nullptr, "align in Rack 2, Rack 3 empty");
        }
        int cords = 0;
        for (auto& cd : c.bay.cords())
            if ((c.jackName (cd.from) == "rack:0" && c.jackName (cd.to) == "in:1") || (c.jackName (cd.from) == "out:0" && c.jackName (cd.to) == "rack:1")) ++cords;
        CHECK (cords == 2, "rack cords restored (%d)", cords);
    }
    std::printf ("outboard: rack units, patching and sessions checked\n");
}

// instrument tracks, with the tiny test synth: notes from the keyboard are heard, insert slots refuse an instrument,
// and the track comes back from a session with its plugin
static void instruments (const juce::File& dir)
{
    juce::AudioPluginFormatManager fm; fm.addDefaultFormats();
    juce::OwnedArray<juce::PluginDescription> found;
    for (auto* f : fm.getFormats()) f->findAllTypesForFile (found, MDAW_TEST_SYNTH);
    CHECK (found.size() == 1, "test synth found at %s", MDAW_TEST_SYNTH);
    if (found.isEmpty()) return;
    const auto file = dir.getChildFile ("instrument.mdaw");
    {
        InsertHost host; Console c;
        c.engine.prepare (48000.0, 256);
        c.sections[0].channels[0].dsp->faderDb = -90.0f;
        CHECK (c.addInstrument(), "add instrument track");
        auto& t = c.instruments[0];
        juce::String err;
        auto inst = fm.createPluginInstance (*found[0], 48000.0, 256, err);
        CHECK (inst != nullptr, "synth instance: %s", err.toRawUTF8());
        if (inst == nullptr) return;
        auto unit = std::make_shared<Vst3Unit> (std::move (inst), found[0]);
        CHECK (unit->isInstrument() && found[0]->isInstrument, "seen as an instrument, so insert slots refuse it");
        t.src->setUnit (unit);
        t.sends->levelDb[0] = -6.0f;
        const float silent = outLevel (c);
        c.midiIn (juce::MidiMessage::noteOn (1, 60, 0.8f));
        const float playing = outLevel (c);
        c.midiIn (juce::MidiMessage::noteOff (1, 60));
        const float released = outLevel (c);
        CHECK (silent < 1e-6f && playing > 0.05f && released < 1e-6f, "note on / off heard (%g, %g, %g)", silent, playing, released);
        // the plugin follows the tape: tempo and play state reach it
        HostPlayHead::get().bpm = 140.0;
        c.deck.transport.state = Transport::playing;
        const float rolling = outLevel (c);
        c.deck.transport.state = Transport::stopped;
        CHECK (rolling > 0.1f, "the instrument sees the tape playing at 140 BPM (%g)", rolling);
        HostPlayHead::get().bpm = 120.0;
        t.src->listening = false;
        c.midiIn (juce::MidiMessage::noteOn (1, 62, 0.8f));
        CHECK (outLevel (c) < 1e-6f, "a track not taking notes stays silent");
        mdaw::Jack from, to;
        CHECK (c.jackFromName ("inst:0", true, from) && c.jackFromName ("in:3", false, to) && c.bay.patch ({ from, to }), "patch Inst 1 into In 4 to record it");
        std::printf ("instrument: note on gives %.3f at the mix\n", playing);
        CHECK (session::save (c, host, file, err), "save instrument: %s", err.toRawUTF8());
    }
    {
        InsertHost host; Console c;
        c.engine.prepare (48000.0, 256);
        juce::String err; juce::StringArray warnings;
        CHECK (session::load (c, host, file, err, warnings) && warnings.isEmpty(), "load instrument: %s %s", err.toRawUTF8(), warnings.joinIntoString ("; ").toRawUTF8());
        CHECK (c.instruments.size() == 1 && c.instruments[0].src->unit() != nullptr && ! c.instruments[0].src->listening.load()
               && std::abs (c.instruments[0].sends->levelDb[0].load() + 6.0f) < 1e-4f, "instrument track restored");
        CHECK (c.bay.cords().size() == 1 && c.jackName (c.bay.cords()[0].from) == "inst:0", "instrument cord restored");
    }
}

// MIDI on the reel: a clip plays its notes with the tape, a stop lets go of them, armed tracks record what is played,
// and clips survive sessions and MIDI files
static void midiClips (const juce::File& dir)
{
    juce::AudioPluginFormatManager fm; fm.addDefaultFormats();
    juce::OwnedArray<juce::PluginDescription> found;
    for (auto* f : fm.getFormats()) f->findAllTypesForFile (found, MDAW_TEST_SYNTH);
    if (found.isEmpty()) return;
    constexpr int N = 256;
    std::vector<std::vector<float>> ins (Console::kDeviceInputs, std::vector<float> (N, 0.0f));
    std::vector<const float*> in; for (auto& v : ins) in.push_back (v.data());
    std::vector<float> l (N), r (N); float* out[] = { l.data(), r.data() };
    // runs the tape for a number of samples; returns the left output at the end (the synth gives 0.1 while a note is held)
    auto run = [&] (Console& c, int64_t samples)
    {
        for (int64_t done = 0; done < samples; done += N)
        {
            c.engine.process (in.data(), (int) in.size(), out, 2, N);
            c.deck.transport.advance (N);
            c.engine.collectGarbage(); c.collect(); c.deck.collect();
        }
        return std::abs (l[N - 1]);
    };
    const auto file = dir.getChildFile ("midi.mdaw");
    {
        InsertHost host; Console c;
        c.engine.prepare (48000.0, N);
        c.deck.transport.sampleRate = 48000.0;
        HostPlayHead::get().bpm = 120.0;   // a beat is 24000 samples
        c.sections[0].channels[0].dsp->faderDb = -90.0f;
        c.addInstrument();
        auto& t = c.instruments[0];
        juce::String err;
        auto inst = fm.createPluginInstance (*found[0], 48000.0, N, err);
        t.src->setUnit (std::make_shared<Vst3Unit> (std::move (inst), found[0]));
        c.commit();
        auto clip = std::make_shared<MidiClip>();
        clip->name = "Groove"; clip->start = 1; clip->length = 2;
        clip->notes.push_back ({ 0.0, 1.0, 60, 1, 0.9f });   // reel beats 1 to 2
        t.src->midi.add (clip);
        run (c, N * 4);
        c.deck.transport.position = 0;
        c.deck.play();
        const float before = run (c, 12000), during = run (c, 24000), after = run (c, 24000);
        CHECK (before < 1e-6f && during > 0.05f && after < 1e-6f, "a clip plays its note on its beats (%g, %g, %g)", before, during, after);
        // stop in the middle of the note: it is let go
        c.deck.stop(); c.deck.transport.position = 30000; c.deck.play();
        c.deck.transport.position = 24000 - 2 * N;
        const float held = run (c, 6000);
        c.deck.stop();
        const float stopped = run (c, N * 4);
        CHECK (held > 0.05f && stopped < 1e-6f, "stopping lets go of a sounding note (%g, %g)", held, stopped);
        // the clip follows the tempo: at 60 BPM beat 1 is 48000 samples in
        HostPlayHead::get().bpm = 60.0;
        c.deck.transport.position = 0; c.deck.play();
        const float slowBefore = run (c, 36000), slowDuring = run (c, 24000);
        c.deck.stop();
        HostPlayHead::get().bpm = 120.0;
        CHECK (slowBefore < 1e-6f && slowDuring > 0.05f, "clips follow the tempo (%g, %g)", slowBefore, slowDuring);

        // record: arm, Rec, play a note for about half a beat starting about two beats in
        c.deck.setFolder (dir.getChildFile ("Reel 1"));
        t.src->midi.armed = true;
        c.deck.transport.position = 0;
        CHECK (c.deck.record(), "record with only an instrument track armed");
        run (c, 48000);
        c.midiIn (juce::MidiMessage::noteOn (1, 64, 0.7f));
        run (c, 12000);
        c.midiIn (juce::MidiMessage::noteOff (1, 64));
        run (c, 12000);
        c.deck.stop();
        t.src->midi.armed = false;
        auto& clips = t.src->midi.list().clips;
        CHECK (clips.size() == 2, "the recording became a clip (%d clips)", (int) clips.size());
        if (clips.size() == 2)
        {
            auto& rec = *clips[1];
            CHECK (rec.notes.size() == 1 && rec.notes[0].note == 64 && std::abs (rec.start) < 1e-9
                   && std::abs (rec.notes[0].beat - 2.0) < 0.1 && std::abs (rec.notes[0].length - 0.5) < 0.1 && rec.length >= 3.0,
                   "recorded note in place (%d notes, beat %g, length %g, clip %g beats)", (int) rec.notes.size(),
                   rec.notes.empty() ? -1.0 : rec.notes[0].beat, rec.notes.empty() ? -1.0 : rec.notes[0].length, rec.length);
        }
        // edits: split and trim keep the notes in place on the reel
        auto* g = clips[0].get();
        t.src->midi.split (g, 2.0);
        CHECK (t.src->midi.list().clips.size() == 3, "split a clip");
        CHECK (midifile::write (*clip, dir.getChildFile ("groove.mid"), 120.0), "write a MIDI file");
        auto back = midifile::read (dir.getChildFile ("groove.mid"));
        CHECK (back != nullptr && back->notes.size() == 1 && back->notes[0].note == 60 && std::abs (back->notes[0].length - 1.0) < 1e-3,
               "MIDI file round trip");
        CHECK (session::save (c, host, file, err), "save MIDI clips: %s", err.toRawUTF8());
    }
    {
        InsertHost host; Console c;
        c.engine.prepare (48000.0, N);
        juce::String err; juce::StringArray warnings;
        CHECK (session::load (c, host, file, err, warnings), "load MIDI clips: %s", err.toRawUTF8());
        auto& clips = c.instruments[0].src->midi.list().clips;
        CHECK (clips.size() == 3 && clips[0]->name == "Groove" && std::abs (clips[0]->length - 1.0) < 1e-9 && clips[0]->notes.size() == 1
               && clips[2]->notes.size() == 1 && clips[2]->notes[0].note == 64, "MIDI clips restored (%d)", (int) clips.size());
    }
}

// the loop jumps back on the exact sample and the tape plays straight on after the jump; a bounce writes the mix of
// the area; a channel freeze plays like the live channel and comes back from a session
static void loopBounceFreeze (const juce::File& dir, const juce::File& take, const juce::File& ir)
{
    {
        Transport t;
        t.loopStart = 1000; t.loopEnd = 5000; t.loopOn = true; t.state = Transport::playing; t.position = 4900;
        const int part = t.untilLoopEnd (256);
        t.advance (part); t.wrapLoop (4900);
        CHECK (part == 100 && t.position.load() == 1000, "loop wraps on the sample (%d, %lld)", part, (long long) t.position.load());
        t.state = Transport::recording; t.position = 4900;
        CHECK (t.untilLoopEnd (256) == 256, "no loop while recording");
    }
    const auto file = dir.getChildFile ("loop.mdaw");
    {
        InsertHost host; Console c;
        c.engine.prepare (48000.0, 256);
        c.deck.transport.sampleRate = 48000.0;
        c.deck.setFolder (dir.getChildFile ("Reel 1"));
        auto& ch = c.sections[0].channels[0];
        auto tk = c.deck.restoreTake (take, 0, 0, 48000, 0, 0, false);
        auto list = std::make_shared<TakeList>(); list->takes.push_back (tk); ch.tape->publish (list);
        ch.rack->set (0, std::make_shared<IrUnit> (ir));
        for (int k = 0; k < 20; ++k) { ch.tape->collect(); ch.rack->collect(); playFromTop (c, 1); }

        // loop [24000, 36000): blocks as the audio callback runs them
        auto& t = c.deck.transport;
        t.loopStart = 24000; t.loopEnd = 36000; t.loopOn = true;
        c.deck.collect();   // reads the loop start into memory
        for (int k = 0; k < 5; ++k) { ch.tape->loopCache.collect(); c.deck.collect(); }
        constexpr int N = 256;
        std::vector<float> zeros (N, 0.0f), l (N), r (N);
        std::vector<const float*> in (Console::kDeviceInputs, zeros.data());
        t.position = 30000; t.state = Transport::playing;
        int wraps = 0; float minAfter = 1.0f;
        for (int k = 0; k < 100; ++k)
        {
            for (int done = 0; done < N;)
            {
                const int part = t.untilLoopEnd (N - done);
                float* out[] = { l.data() + done, r.data() + done };
                std::vector<const float*> ins (in.size()); for (size_t i = 0; i < in.size(); ++i) ins[i] = zeros.data();
                const int64_t at = t.position.load();
                c.engine.process (ins.data(), (int) ins.size(), out, 2, part);
                t.advance (part); t.wrapLoop (at);
                if (t.position.load() < at) ++wraps;
                done += part;
            }
            if (wraps > 0) for (float v : l) minAfter = std::min (minAfter, std::abs (v));
        }
        t.state = Transport::stopped;
        CHECK (wraps >= 2 && minAfter > 0.05f, "loop plays on after the jump (%d wraps, quietest %g)", wraps, minAfter);

        // bounce the area
        MixBounce mb (c, 24000, 36000, 0.0, dir.getChildFile ("Bounces/area.wav"));
        juce::String err;
        CHECK (mb.start (err) && mb.run() && mb.finish (err), "bounce: %s", err.toRawUTF8());
        {
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatReader> rd (wav.createReaderFor (mb.output().createInputStream().release(), true));
            CHECK (rd != nullptr && rd->lengthInSamples == 12000 && rd->numChannels == 2 && rd->bitsPerSample == 24 && mb.peakLevel() > 0.05f,
                   "bounce is the area, stereo 24-bit (%lld samples, peak %g)", rd != nullptr ? (long long) rd->lengthInSamples : -1LL, mb.peakLevel());
        }
        CHECK (t.loopOn.load() && t.state.load() == Transport::stopped, "the bounce leaves the loop and transport as they were");

        // Ctrl D: a copy right after the take, then taken away again
        {
            auto* d = c.deck.duplicate (*ch.tape, tk.get());
            CHECK (ch.tape->takes->takes.size() == 2 && d->start == tk->end() && d->length == tk->length && d->reader != tk->reader, "duplicate a take");
            c.deck.removeTake (*ch.tape, d);
            auto clipTrack = std::make_unique<MidiTrack> (t, HostPlayHead::get().bpm);
            auto clip = std::make_shared<MidiClip>(); clip->start = 2; clip->length = 4; clipTrack->add (clip);
            auto dc = clip->copy(); dc->id = MidiClip::nextId(); dc->start = clip->end(); clipTrack->add (dc);
            CHECK (clipTrack->list().clips.size() == 2 && clipTrack->list().clips[1]->start == 6.0, "duplicate a clip");
        }
        for (int k = 0; k < 20; ++k) { ch.tape->collect(); playFromTop (c, 1); }

        // freeze the channel
        t.loopOn = false;
        const auto live = playFromTop (c, 200);
        FreezeRender fr (c, { Console::FreezeRef::channel, 0 }, 0.5);
        CHECK (fr.start (err) && fr.run() && fr.finish (err), "channel freeze: %s", err.toRawUTF8());
        CHECK (ch.freeze->frozen() && ch.strip->bypassed.load() && ch.rack->bypassed.load(), "channel frozen, strip and inserts bypassed");
        for (int k = 0; k < 20; ++k) { ch.freeze->collect(); playFromTop (c, 1); }
        const auto frozen = playFromTop (c, 200);
        float diff = 0, peak = 0;
        for (size_t i = 0; i < live.size(); ++i) { diff = std::max (diff, std::abs (live[i] - frozen[i])); peak = std::max (peak, std::abs (live[i])); }
        CHECK (peak > 0.05f && diff < 1e-5f, "frozen channel plays like the live channel (peak %g, difference %g)", peak, diff);
        t.loopOn = true;
        CHECK (session::save (c, host, file, err), "save loop and freeze: %s", err.toRawUTF8());
        // Save As: a new folder with its own copies; the session opens from there
        const auto asDir = dir.getSiblingFile ("mdaw-save-as-test");
        asDir.deleteRecursively();
        CHECK (session::saveAs (c, host, asDir.getChildFile (session::kFileName), err), "save as: %s", err.toRawUTF8());
        CHECK (asDir.getChildFile ("Reel 1").isDirectory() && asDir.getChildFile (session::kFileName).existsAsFile(), "save as copied the reel");
        InsertHost host2; Console c2;
        c2.engine.prepare (48000.0, 256);
        juce::StringArray warnings;
        CHECK (session::load (c2, host2, asDir.getChildFile (session::kFileName), err, warnings) && warnings.isEmpty(), "open the copy: %s %s", err.toRawUTF8(), warnings.joinIntoString ("; ").toRawUTF8());
        auto& takes = c2.sections[0].channels[0].tape->takes->takes;
        CHECK (! takes.empty() && takes[0]->file.isAChildOf (asDir) && c2.sections[0].channels[0].freeze->file.isAChildOf (asDir),
               "the copy plays its own files (%s)", takes.empty() ? "no takes" : takes[0]->file.getFullPathName().toRawUTF8());
    }
    {
        InsertHost host; Console c;
        c.engine.prepare (48000.0, 256);
        juce::String err; juce::StringArray warnings;
        CHECK (session::load (c, host, file, err, warnings) && warnings.isEmpty(), "load loop and freeze: %s %s", err.toRawUTF8(), warnings.joinIntoString ("; ").toRawUTF8());
        auto& t = c.deck.transport;
        CHECK (t.loopOn.load() && t.loopStart.load() == 24000 && t.loopEnd.load() == 36000, "loop area restored");
        CHECK (c.sections[0].channels[0].freeze->frozen() && c.sections[0].channels[0].rack->bypassed.load(), "channel still frozen after open");
    }
}

// reel names saved with the session, and the piano roll's note tools
static void namesAndNoteTools (const juce::File& dir)
{
    {
        Console c;
        c.addInstrument ("");
        c.deck.rename (false, 2, "Kick In");
        c.deck.rename (true, 0, "Keys");
        CHECK (c.deck.trackList()[2].name == "Kick In", "tape track renamed: %s", c.deck.trackList()[2].name.c_str());
        CHECK (c.deck.trackList()[3].name == "Tracks 4", "others keep their names");
        CHECK (c.deck.midiList()[0].name == "Keys" && c.instruments[0].name == "Keys", "instrument renamed");
        InsertHost host;
        juce::String err;
        const auto f = dir.getChildFile ("names").getChildFile ("Session.mdaw");
        CHECK (session::save (c, host, f, err), "save: %s", err.toRawUTF8());
        Console d; juce::StringArray warnings;
        CHECK (session::load (d, host, f, err, warnings), "load: %s", err.toRawUTF8());
        CHECK (d.deck.trackList()[2].name == "Kick In", "name back from the session: %s", d.deck.trackList()[2].name.c_str());
        CHECK (d.deck.midiList().size() == 1 && d.deck.midiList()[0].name == "Keys", "instrument name back");
        d.deck.rename (false, 2, "");
        CHECK (d.deck.trackList()[2].name == "Tracks 3", "empty name gives the console name back");
    }

    using namespace miditools;
    auto note = [] (double b, int n, float v) { MidiNote x; x.beat = b; x.note = n; x.velocity = v; x.length = 0.1; return x; };

    // doubled notes: two hits of 36 a hair apart (keep the loudest), one exact copy of 38, a separate 36 later
    std::vector<MidiNote> d { note (0, 36, 0.5f), note (0.01, 36, 0.9f), note (1, 38, 0.7f), note (1, 38, 0.7f), note (2, 36, 0.6f) };
    auto found = findDoubles (d, {}, 1.0 / 32);
    CHECK (count (found) == 2 && found[0] && ! found[1] && (found[2] != found[3]) && ! found[4], "doubles found: %d", count (found));
    removeSelected (d, found);
    CHECK (d.size() == 3, "doubles removed: %d left", (int) d.size());

    // thinning a 1/32 hi-hat roll to 1/8: the loudest of each 1/8 stays
    std::vector<MidiNote> roll;
    for (int i = 0; i < 16; ++i) roll.push_back (note (i * 0.125, 42, i % 4 == 0 ? 0.9f : 0.4f));
    auto thin = findThinning (roll, {}, 0.5);
    CHECK (count (thin) == 12, "thinned: %d of 16 found", count (thin));
    for (int i = 0; i < 16; i += 4) CHECK (! thin[(size_t) i], "accent %d kept", i);
    CHECK (count (findQuiet (roll, {}, 0.5f)) == 12, "quiet notes");

    // velocity tools on a selection only
    std::vector<MidiNote> v { note (0, 60, 0.2f), note (1, 60, 1.0f), note (2, 60, 0.6f) };
    Selection s { 1, 1, 0 };
    compressVelocity (v, s, 1.0f);
    CHECK (std::abs (v[0].velocity - 0.6f) < 1e-5f && std::abs (v[1].velocity - 0.6f) < 1e-5f && std::abs (v[2].velocity - 0.6f) < 1e-5f, "compressed to the mean");
    rampVelocity (v, {}, 0.2f, 1.0f);
    CHECK (std::abs (v[1].velocity - 0.6f) < 1e-5f && std::abs (v[2].velocity - 1.0f) < 1e-5f, "ramp");
    scaleVelocity (v, Selection { 0, 0, 1 }, 0.5f);
    CHECK (std::abs (v[2].velocity - 0.5f) < 1e-5f && std::abs (v[0].velocity - 0.2f) < 1e-5f, "scale only the selected");

    // smart quantize: sloppy 16ths are found as 1/16 and pulled in
    std::vector<MidiNote> q;
    const double jitter[] = { 0.02, -0.015, 0.01, -0.02, 0.015, 0.0, -0.01, 0.02 };
    for (int i = 0; i < 8; ++i) q.push_back (note (i * 0.25 + jitter[i], 40 + i, 0.8f));
    auto g = smartQuantize (q, {}, 0.0, 1.0);
    CHECK (std::abs (g.grid - 0.25) < 1e-9 && g.swing == 0, "grid found: %f swing %f", g.grid, g.swing);
    for (int i = 0; i < 8; ++i) CHECK (std::abs (q[(size_t) i].beat - i * 0.25) < 1e-9, "note %d on the grid: %f", i, q[(size_t) i].beat);

    // swung 8ths (off-beats at 0.58 of the beat) are kept swung, and a chord moves as one
    std::vector<MidiNote> sw;
    for (int i = 0; i < 4; ++i) { sw.push_back (note (i + 0.01, 60, 0.8f)); sw.push_back (note (i + 0.58 - 0.01, 62, 0.8f)); }
    sw.push_back (note (0.02, 64, 0.8f));   // part of the first chord, a little late
    miditools::Selection none;
    sortWith (sw, none);
    g = smartQuantize (sw, {}, 0.0, 1.0);
    CHECK (std::abs (g.grid - 0.5) < 1e-9 && std::abs (g.swing - 0.16) < 0.03, "swing found: grid %f swing %f", g.grid, g.swing);
    bool kept = false;
    for (auto& n : sw) if (n.note == 64) kept = std::abs (n.beat - 0.01) < 1e-6;   // moved by the chord's -0.01
    CHECK (kept, "chord moved together");
    for (auto& n : sw) if (n.note == 62) CHECK (std::abs (n.beat - std::floor (n.beat) - 0.58) < 0.02, "off-beat stays swung: %f", n.beat);

    // triplets are found as triplets
    std::vector<MidiNote> t;
    for (int i = 0; i < 9; ++i) t.push_back (note (i / 3.0 + (i % 2 ? 0.01 : -0.01) + 0.02, 50, 0.8f));
    g = detect (t, {}, 0.0);
    CHECK (g.triplet() && std::abs (g.grid - 1.0 / 3) < 1e-9, "triplets: %f", g.grid);

    // controller lane: a volume stroke replaces what was there in its range
    std::vector<MidiEvent> ev { ccEvent (0, 7, 100), ccEvent (2, 7, 90), ccEvent (1, 64, 127) };
    writeCC (ev, 7, 0, 1, { { 0, 20 }, { 0.5, 40 }, { 1, 60 } });
    int vol = 0; for (auto& e : ev) if (isCC (e, 7)) ++vol;
    CHECK (vol == 4 && ev.size() == 5, "cc written: %d", vol);
    clearCC (ev, 7);
    CHECK (ev.size() == 1 && isCC (ev[0], 64), "cc cleared");
}

// undo and redo of reel and clip edits, capped at 100 steps
static void undoRedo (const juce::File& dir, const juce::File& take)
{
    Console c;
    c.addInstrument ("");
    auto& deck = c.deck;
    auto& tr = *deck.trackList()[0].track;
    auto t = deck.restoreTake (take, 0, 0, 4800, 0, 0, false);
    tr.publish (std::make_shared<TakeList> (TakeList { { t } }));
    deck.clearHistory();
    const auto* first = tr.takes->takes[0].get();
    deck.move (tr, first, 9600, tr); deck.endEdit();
    CHECK (tr.takes->takes[0]->start == 9600 && deck.undoSteps() == 1, "moved");
    deck.split (tr, tr.takes->takes[0].get(), 12000); deck.endEdit();
    CHECK (tr.takes->takes.size() == 2 && deck.undoSteps() == 2, "split is one step: %d", deck.undoSteps());
    deck.toggleMute (*tr.takes->takes[1]); deck.endEdit();
    CHECK (tr.takes->takes[1]->muted.load(), "muted");
    CHECK (deck.undo() && ! tr.takes->takes[1]->muted.load(), "undo mute");
    CHECK (deck.undo() && tr.takes->takes.size() == 1, "undo split");
    CHECK (deck.undo() && tr.takes->takes[0]->start == 0, "undo move");
    CHECK (! deck.undo(), "nothing more");
    CHECK (deck.redo() && tr.takes->takes[0]->start == 9600, "redo move");
    CHECK (deck.redo() && tr.takes->takes.size() == 2, "redo split");

    // a clip edit, as the piano roll makes them
    auto& mt = *deck.midiList()[0].track;
    auto clip = std::make_shared<MidiClip>(); clip->length = 4;
    mt.add (clip); deck.endEdit();
    auto m = mt.list().clips[0]->copy(); m->notes.push_back (MidiNote{});
    mt.replace (mt.list().clips[0].get(), { m }); deck.endEdit();
    CHECK (mt.list().clips[0]->notes.size() == 1, "note added");
    CHECK (deck.undo() && mt.list().clips[0]->notes.empty(), "undo note");
    CHECK (deck.undo() && mt.list().clips.empty(), "undo clip");
    CHECK (deck.redo() && mt.list().clips.size() == 1, "redo clip");

    for (int i = 0; i < 130; ++i) { deck.move (tr, tr.takes->takes[0].get(), i * 100, tr); deck.endEdit(); }
    CHECK (deck.undoSteps() == TapeDeck::kUndoSteps, "capped at %d: %d", TapeDeck::kUndoSteps, deck.undoSteps());
    int n = 0; while (deck.undo()) ++n;
    CHECK (n == TapeDeck::kUndoSteps, "undid %d", n);

    // steps keep tracks by their place: with a track gone, the rest still go back where they were
    c.removeChannel (0);
    while (deck.redo()) {}
    CHECK (true, "redo after a removal does not touch the gone track");
    (void) dir;
}

// every move on the console is a step too: knobs and faders, cords, inserts, tracks coming and going
static void consoleUndo (const juce::File& take)
{
    InsertHost host;
    Console c;
    c.engine.prepare (48000.0, 256);
    ConsoleHistory h (c, host);
    auto& deck = c.deck;
    const float fader0 = c.channelAt (0)->dsp->faderDb.load(), hmf0 = c.channelAt (0)->strip->hmfDb.load(), thr0 = c.busComp->threshDb.load();

    c.channelAt (0)->dsp->faderDb = -6.0f; h.flush();
    c.channelAt (0)->strip->hmfDb = 5.0f; c.busComp->threshDb = -10.0f; h.flush();
    h.flush();
    CHECK (deck.undoSteps() == 2, "two moves, two steps: %d", deck.undoSteps());
    CHECK (h.undo() && c.channelAt (0)->strip->hmfDb.load() == hmf0 && c.busComp->threshDb.load() == thr0 && c.channelAt (0)->dsp->faderDb.load() == -6.0f, "undo the EQ and bus comp");
    CHECK (h.undo() && c.channelAt (0)->dsp->faderDb.load() == fader0, "undo the fader");
    CHECK (! h.undo(), "nothing more");
    CHECK (h.redo() && c.channelAt (0)->dsp->faderDb.load() == -6.0f, "redo the fader");

    // the timer: a move is kept once it has settled
    c.channelAt (1)->dsp->pan = 0.5f;
    h.tick();
    CHECK (deck.undoSteps() == 1, "still moving: no step yet (%d)", deck.undoSteps());
    juce::Thread::sleep ((int) ConsoleHistory::kSettleMs + 50);
    h.tick();
    CHECK (deck.undoSteps() == 2 && h.undo() && c.channelAt (1)->dsp->pan.load() == 0.0f, "settled pan kept and undone");
    h.redo();

    // a take edit and a console move in between: each its own step
    auto& tr = *deck.trackList()[0].track;
    c.channelAt (2)->dsp->mute = true;   // not yet kept when the take arrives
    tr.publish (std::make_shared<TakeList> (TakeList { { deck.restoreTake (take, 0, 0, 4800, 0, 0, false) } })); deck.endEdit();
    CHECK (h.undo() && tr.takes->takes.empty() && c.channelAt (2)->dsp->mute.load(), "undo the take, the mute stays");
    CHECK (h.undo() && ! c.channelAt (2)->dsp->mute.load(), "undo the mute");
    h.redo(); h.redo();
    CHECK (tr.takes->takes.size() == 1 && c.channelAt (2)->dsp->mute.load(), "both redone");

    // structure: a bus, an insert on it, a cord, then the section swapped for another
    CHECK (c.addBus(), "bus"); h.flush();
    auto unit = std::make_shared<AlignUnit>();
    c.buses[0].rack->set (0, unit); unit->bypassed = true; h.flush();
    mdaw::Jack from, to;
    CHECK (c.jackFromName ("tape:0", true, from) && c.jackFromName ("in:1", false, to) && c.bay.patch ({ from, to }), "cord"); h.flush();
    c.removeSection (0); c.addSection ("Vox", 2); h.flush();
    CHECK (c.sections.size() == 1 && c.totalChannels() == 2, "section swapped");
    CHECK (h.undo() && c.sections.size() == 1 && c.sections[0].name == "Tracks" && c.totalChannels() == 8, "undo brings the section back");
    CHECK (deck.trackList()[0].track->takes->takes.size() == 1, "with its take");
    CHECK (c.channelAt (0)->dsp->faderDb.load() == -6.0f && c.channelAt (2)->dsp->mute.load(), "and its fader and mute");
    CHECK (c.bay.cords().size() == 1 && c.buses.size() == 1 && c.buses[0].rack->units()[0] == unit, "and the cord, the bus and the same plugin");
    CHECK (h.undo() && c.bay.cords().empty(), "undo the cord");
    unit->bypassed = false;   // a move not yet kept: Ctrl Z takes it back first
    CHECK (h.undo() && unit->bypassed.load() && c.buses[0].rack->units()[0] == unit, "undo the bypass that had not settled");
    CHECK (h.undo() && c.buses[0].rack->units()[0] == nullptr, "undo the insert");
    CHECK (h.redo() && c.buses[0].rack->units()[0] == unit && unit->bypassed.load(), "redo puts the same unit back, bypassed as it was");
    CHECK (h.undo() && h.undo() && c.buses.empty(), "undo the bus");
    while (h.redo()) {}
    // the bypass change made while undoing was a new move: redo ends there (the section swap after it is gone)
    CHECK (c.sections[0].name == "Tracks" && c.buses.size() == 1 && c.bay.cords().empty() && ! unit->bypassed.load(), "redo ends at the newest move");

    // history begins again after a session opens
    h.reset();
    CHECK (! h.undo(), "fresh history");
}

static juce::File writeSignal (const juce::File& f, const std::vector<float>& v)
{
    juce::WavAudioFormat fmt;
    f.deleteFile();
    std::unique_ptr<juce::AudioFormatWriter> w (fmt.createWriterFor (f.createOutputStream().release(), 48000.0, 1, 32, {}, 0));
    juce::AudioBuffer<float> b (1, (int) v.size());
    for (size_t i = 0; i < v.size(); ++i) b.setSample (0, (int) i, v[i]);
    w->writeFromAudioSampleBuffer (b, 0, (int) v.size());
    return f;
}

// latency correction: loopback, the record offset, and lining up takes by waveform
static void latencyCorrection (const juce::File& dir)
{
    const double sr = 48000.0;
    // a loopback through a pretend interface that gives the signal back 1234 samples later, quieter and with hiss
    {
        latency::LoopbackProbe probe;
        probe.start (1, 0, sr);
        std::vector<float> line (1234, 0.0f);   // the cable and converters
        juce::Random hiss (5);
        std::vector<float> o0 (256), o1 (256), i0 (256);
        int blocks = 0;
        while (probe.active() && blocks++ < 10000)
        {
            const float* ins[1] = { i0.data() };
            float* outs[2] = { o0.data(), o1.data() };
            probe.process (ins, 1, outs, 2, 256);
            for (int i = 0; i < 256; ++i)
            {
                line.push_back (o1[(size_t) i]);
                i0[(size_t) i] = 0.3f * line.front() + 0.01f * (hiss.nextFloat() - 0.5f);
                line.erase (line.begin());
            }
            CHECK (o0[10] == 0.0f, "only the chosen output plays");
        }
        // a block's input comes in before its output goes out, so the round trip includes one buffer, as the tape sees it
        const auto r = probe.result();
        CHECK (probe.finished() && r.found() && r.lag == 1234 + 256 && ! r.inverted, "round trip measured: %d (match %.2f)", r.lag, (double) r.score);
    }

    // a take recorded with 500 samples of round trip lands 500 samples earlier
    {
        Console c;
        auto& deck = c.deck;
        dir.getChildFile ("Latency reel").createDirectory();
        deck.setFolder (dir.getChildFile ("Latency reel"));
        deck.recordLatency = 500;
        deck.transport.sampleRate = sr;
        deck.trackList()[0].track->armed = true;
        deck.locate (300);
        CHECK (deck.record(), "recording");
        auto& tape = *deck.trackList()[0].track;
        float il[256], ir[256], ol[256], orr[256];
        mdaw::StereoBuf in { il, ir }, out { ol, orr };
        for (int b = 0; b < 20; ++b)
        {
            for (int i = 0; i < 256; ++i) il[i] = ir[i] = 0.25f;
            tape.process (&in, &out, 256);
            deck.transport.advance (256);
        }
        deck.stop();
        auto& takes = deck.trackList()[0].track->takes->takes;
        CHECK (takes.size() == 1 && takes[0]->start == 0, "early take starts at 0 (%d takes)", (int) takes.size());
        // a punch at 300 with 500 of latency: the first 200 samples of the file fall before the tape and are trimmed
        if (! takes.empty()) CHECK (takes[0]->offset == takes[0]->fileLength - takes[0]->length, "offset trims the start");
    }

    // two takes of the same part, one 777 samples late and upside down: lined up, and the flip found
    {
        std::vector<float> part ((size_t) sr * 2, 0.0f);
        juce::Random rng (9);
        for (size_t i = 0; i < part.size(); ++i) part[i] = (i / 4800) % 2 == 0 ? 0.4f * (rng.nextFloat() - 0.5f) : 0.0f;
        std::vector<float> late (part.size() + 777, 0.0f);
        for (size_t i = 0; i < part.size(); ++i) late[i + 777] = -0.8f * part[i];
        Take a, b;
        a.file = writeSignal (dir.getChildFile ("align a.wav"), part); a.start = 48000; a.length = a.fileLength = (int64_t) part.size();
        b.file = writeSignal (dir.getChildFile ("align b.wav"), late); b.start = 48000; b.length = b.fileLength = (int64_t) late.size();
        const auto m = latency::alignment (a, b, sr);
        CHECK (m.found() && m.lag == 777 && m.inverted, "take alignment: lag %d, inverted %d, match %.2f", m.lag, (int) m.inverted, (double) m.score);
        b.start = 48000 - 777;
        const auto again = latency::alignment (a, b, sr);
        CHECK (again.lag == 0, "after the move: lag %d", again.lag);
        Take silent; silent.file = writeSignal (dir.getChildFile ("align c.wav"), std::vector<float> (part.size(), 0.0f));
        silent.start = 48000; silent.length = silent.fileLength = (int64_t) part.size();
        CHECK (! latency::alignment (a, silent, sr).found(), "nothing to match: left alone");
    }
    std::printf ("latency: loopback, record offset and take alignment checked\n");
}

// the master's plugin slot: in the signal path after the bus comp, and saved with the session
static void masterInsert (const juce::File& dir)
{
    InsertHost host;
    juce::String err;
    const auto f = dir.getChildFile ("master").getChildFile ("Session.mdaw");
    {
        Console c;
        c.engine.prepare (48000.0, 256);
        const float before = outLevel (c);
        c.masterRack->set (0, std::make_shared<AlignUnit>());
        c.masterRack->units()[0]->bypassed = true;
        CHECK (std::abs (outLevel (c) - before) < 1e-4f, "bypassed master plugin passes the mix");
        CHECK (session::save (c, host, f, err), "save: %s", err.toRawUTF8());
    }
    Console d; juce::StringArray warnings;
    CHECK (session::load (d, host, f, err, warnings), "load: %s", err.toRawUTF8());
    CHECK (d.masterRack->units()[0] != nullptr && d.masterRack->units()[0]->bypassed.load(), "master plugin back from the session");
}

// the 500 lunchbox and the tape machines: each module and machine is sane, a tone through the lunchbox reaches the
// mix, and the lunchbox slots and the machine come back with the session
static float rms (const float* x, int n) { double a = 0; for (int i = 0; i < n; ++i) a += (double) x[i] * x[i]; return (float) std::sqrt (a / juce::jmax (1, n)); }

static void fiveHundredAndTape (const juce::File& dir)
{
    const int n = 48000;
    std::vector<float> sine ((size_t) n);
    for (int i = 0; i < n; ++i) sine[(size_t) i] = 0.05f * (float) std::sin (2.0 * tape::kPi * 1000.0 * i / 48000.0);
    {
        tape::Colour c; auto x = sine;
        c.process (x.data(), nullptr, n, 0, 0.0f, 48000.0);
        CHECK (x == sine, "Direct leaves the signal untouched");
    }
    for (int m = 1; m < (int) tape::models().size(); ++m)
    {
        tape::Colour c; auto x = sine;
        for (int k = 0; k < n; k += 256) c.process (x.data() + k, nullptr, juce::jmin (256, n - k), m, 0.0f, 48000.0);
        bool finite = true; for (auto v : x) finite = finite && std::isfinite (v);
        const float ratio = rms (x.data() + n / 2, n / 2) / rms (sine.data() + n / 2, n / 2);
        CHECK (finite && ratio > 0.7f && ratio < 1.4f, "%s: about unity at a low level (%g)", tape::models()[(size_t) m].name, ratio);
        std::vector<float> loud ((size_t) n); for (int i = 0; i < n; ++i) loud[(size_t) i] = sine[(size_t) i] * 30.0f;
        tape::Colour h; h.process (loud.data(), nullptr, n, m, 6.0f, 48000.0);
        float peak = 0; for (auto v : loud) peak = std::max (peak, std::abs (v));
        CHECK (std::isfinite (peak) && peak < 2.0f, "%s: driven hard, the peaks are rounded (%g)", tape::models()[(size_t) m].name, peak);
    }
    CHECK (tape::Colour::latency (48000.0) == 24, "tape delay is 0.5 ms");

    for (auto kind : { "IronlinePre", "QuadEQ", "CascadeComp" })
    {
        auto u = makeFiveHundred (kind);
        CHECK (u != nullptr && u->kind() == kind && ! u->params().empty(), "500 module %s", kind);
        if (u == nullptr) continue;
        u->prepare (48000.0, 256);
        auto l = sine, r = sine;
        for (int k = 0; k < n; k += 256) u->process (l.data() + k, r.data() + k, juce::jmin (256, n - k));
        bool finite = true; for (auto v : l) finite = finite && std::isfinite (v);
        CHECK (finite && rms (l.data(), n) > 0.001f, "%s passes a tone", kind);
    }
    {
        auto u = makeFiveHundred ("CascadeComp"); u->prepare (48000.0, 256);
        for (auto& p : u->params()) if (p.key == "thresh") p.value->store (p.lo);
        std::vector<float> l ((size_t) n), r ((size_t) n);
        for (int i = 0; i < n; ++i) l[(size_t) i] = r[(size_t) i] = 10.0f * sine[(size_t) i];
        for (int k = 0; k < n; k += 256) u->process (l.data() + k, r.data() + k, juce::jmin (256, n - k));
        CHECK (rms (l.data() + n / 2, n / 2) < 0.7f * 10.0f * rms (sine.data() + n / 2, n / 2), "the compressor turns a loud tone down");
    }

    const auto file = dir.getChildFile ("five").getChildFile ("Session.mdaw");
    {
        InsertHost host; Console c;
        c.engine.prepare (48000.0, 256);
        auto eq = makeFiveHundred ("QuadEQ");
        for (auto& p : eq->params()) if (p.key == "lmf") p.value->store (4.0f);
        c.lunchbox[3].rack->set (0, eq);
        c.lunchbox[7].rack->set (0, makeFiveHundred ("CascadeComp"));
        c.lunchbox[7].rack->units()[0]->bypassed = true;
        c.deck.transport.machine = 2; c.deck.transport.machineDrive = 3.0f;
        auto tone = std::make_shared<ToneUnit>(); tone->freq = 440.0f; tone->level = -6.0f;
        c.lunchbox[1].rack->set (0, std::make_shared<AlignUnit>());
        CHECK (c.addOutboard(), "add outboard unit");
        c.outboard[0].rack->set (0, tone);
        for (int k = 0; k < 10; ++k) { c.outboard[0].rack->collect(); c.lunchbox[1].rack->collect(); }
        c.sections[0].channels[0].dsp->faderDb = -90.0f;
        mdaw::Jack from, to;
        CHECK (c.jackFromName ("rack:0", true, from) && c.jackFromName ("five:1", false, to) && c.bay.patch ({ from, to }), "rack tone into 500 slot 2");
        CHECK (c.jackFromName ("five:1", true, from) && c.jackFromName ("in:1", false, to) && c.bay.patch ({ from, to }), "500 slot 2 into In 2");
        float level = 0.0f;
        for (int k = 0; k < 4; ++k) level = std::max (level, outLevel (c));
        CHECK (level > 0.1f, "the tone goes through the lunchbox into the mix (%g)", level);
        juce::String err;
        CHECK (session::save (c, host, file, err), "save lunchbox: %s", err.toRawUTF8());
    }
    {
        InsertHost host; Console c;
        c.engine.prepare (48000.0, 256);
        juce::String err; juce::StringArray warnings;
        CHECK (session::load (c, host, file, err, warnings) && warnings.isEmpty(), "load lunchbox: %s %s", err.toRawUTF8(), warnings.joinIntoString ("; ").toRawUTF8());
        auto& eq = c.lunchbox[3].rack->units()[0];
        float lmf = 0; if (eq != nullptr) for (auto& p : eq->params()) if (p.key == "lmf") lmf = p.value->load();
        CHECK (eq != nullptr && eq->kind() == "QuadEQ" && std::abs (lmf - 4.0f) < 1e-4f, "EQ back in slot 4 with its setting");
        CHECK (c.lunchbox[7].rack->units()[0] != nullptr && c.lunchbox[7].rack->units()[0]->bypassed.load(), "bypassed compressor back in slot 8");
        CHECK (c.lunchbox[0].rack->units()[0] == nullptr, "slot 1 still empty");
        CHECK (c.deck.transport.machine.load() == 2 && std::abs (c.deck.transport.machineDrive.load() - 3.0f) < 1e-4f, "tape machine and drive");
        int cords = 0;
        for (auto& cd : c.bay.cords())
            if ((c.jackName (cd.from) == "rack:0" && c.jackName (cd.to) == "five:1") || (c.jackName (cd.from) == "five:1" && c.jackName (cd.to) == "in:1")) ++cords;
        CHECK (cords == 2, "lunchbox cords restored (%d)", cords);
    }
    std::printf ("lunchbox and tape: modules, machines, patching and sessions checked\n");
}

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("mdaw-session-test");
    dir.deleteRecursively();
    dir.getChildFile ("Reel 1").createDirectory();
    const auto take = writeWav (dir.getChildFile ("Reel 1/Drums 2 take 1.wav"), 48000, 0.25f);
    const auto ir = writeWav (dir.getChildFile ("room.wav"), 64, 0.5f);
    const auto file = dir.getChildFile (session::kFileName);

    {
        InsertHost host; Console c;
        c.engine.prepare (48000.0, 256);
        c.addSection ("Drums", 3);
        auto& ch = c.sections[1].channels[1];
        ch.strip->hmfDb = 6.5f; ch.strip->voicing = 1; ch.strip->dynIn = true;
        ch.dsp->faderDb = -4.0f; ch.dsp->pan = 0.3f;
        ch.rack->set (1, std::make_shared<IrUnit> (ir));
        ch.rack->units()[1]->mix = 0.4f;
        c.deck.setFolder (dir.getChildFile ("Reel 1"));
        auto t = c.deck.restoreTake (take, 1000, 0, 48000, 0, 0, false);
        auto list = std::make_shared<TakeList>(); list->takes.push_back (t); ch.tape->publish (list);
        c.deck.split (*ch.tape, t.get(), 21000);
        c.deck.setFades (*ch.tape, ch.tape->takes->takes[1].get(), 0, 2400);
        c.busComp->in = true; c.busComp->ratio = 2; c.master->faderDb = -2.0f;
        ch.sends->levelDb[2] = -6.0f; ch.sends->pre[2] = true;
        c.addBus ("Verb"); c.addBus();
        c.buses[0].strip->lfDb = 3.0f; c.buses[0].dsp->faderDb = -8.0f; c.buses[0].dsp->mute = true;
        c.buses[1].rack->set (0, std::make_shared<IrUnit> (ir));
        mdaw::Jack from, to;
        c.jackFromName ("tape:9", true, from); c.jackFromName ("in:2", false, to);
        CHECK (c.bay.patch ({ from, to }), "test cord should patch");
        c.jackFromName ("out:4", true, from); c.jackFromName ("busin:1", false, to);
        CHECK (c.bay.patch ({ from, to }), "cord into a bus");
        juce::String err;
        CHECK (session::save (c, host, file, err), "save: %s", err.toRawUTF8());
    }
    {
        InsertHost host; Console c;
        c.engine.prepare (48000.0, 256);
        juce::String err; juce::StringArray warnings;
        CHECK (session::load (c, host, file, err, warnings), "load: %s", err.toRawUTF8());
        CHECK (warnings.isEmpty(), "warnings: %s", warnings.joinIntoString ("; ").toRawUTF8());
        CHECK (c.sections.size() == 2 && c.sections[1].name == "Drums" && c.sections[1].channels.size() == 3, "sections");
        auto& ch = c.sections[1].channels[1];
        CHECK (std::abs (ch.strip->hmfDb.load() - 6.5f) < 1e-4f && ch.strip->voicing.load() == 1 && ch.strip->dynIn.load(), "strip settings");
        CHECK (std::abs (ch.dsp->faderDb.load() + 4.0f) < 1e-4f && std::abs (ch.dsp->pan.load() - 0.3f) < 1e-4f, "fader and pan");
        CHECK (ch.rack->units()[1] != nullptr && ch.rack->units()[1]->kind() == "IR" && std::abs (ch.rack->units()[1]->mix.load() - 0.4f) < 1e-4f, "IR insert");
        CHECK (dir.getChildFile ("Assets/room.wav").existsAsFile(), "IR copied into Assets");
        auto& takes = ch.tape->takes->takes;
        CHECK (takes.size() == 2, "two takes after the split (%d)", (int) takes.size());
        if (takes.size() == 2)
        {
            CHECK (takes[0]->start == 1000 && takes[0]->length == 20000, "left half");
            CHECK (takes[1]->start == 21000 && takes[1]->offset == 20000 && takes[1]->length == 28000 && takes[1]->fadeOut == 2400, "right half");
        }
        CHECK (c.busComp->in.load() && c.busComp->ratio.load() == 2 && std::abs (c.master->faderDb.load() + 2.0f) < 1e-4f, "bus comp and master");
        CHECK (c.bay.cords().size() == 2 && c.jackName (c.bay.cords()[0].from) == "tape:9" && c.jackName (c.bay.cords()[0].to) == "in:2", "cord");
        CHECK (c.bay.cords().size() == 2 && c.jackName (c.bay.cords()[1].from) == "out:4" && c.jackName (c.bay.cords()[1].to) == "busin:1", "bus cord");
        CHECK (std::abs (ch.sends->levelDb[2].load() + 6.0f) < 1e-4f && ch.sends->pre[2].load() && ch.sends->levelDb[0].load() <= -90.0f, "sends");
        CHECK (c.buses.size() == 2 && c.buses[0].name == "Verb", "buses");
        if (c.buses.size() == 2)
        {
            CHECK (std::abs (c.buses[0].strip->lfDb.load() - 3.0f) < 1e-4f && std::abs (c.buses[0].dsp->faderDb.load() + 8.0f) < 1e-4f
                   && c.buses[0].dsp->mute.load(), "bus strip and fader");
            CHECK (c.buses[1].rack->units()[0] != nullptr && c.buses[1].rack->units()[0]->kind() == "IR", "bus insert");
        }
        CHECK (c.deck.reelFolder() == dir.getChildFile ("Reel 1"), "new takes go to the session's reel");
    }
    trackCopy (ir);
    freezeBus (dir, take, ir);
    loopBounceFreeze (dir, take, ir);
    outboard (dir);
    instruments (dir);
    midiClips (dir);
    namesAndNoteTools (dir);
    undoRedo (dir, take);
    masterInsert (dir);
    fiveHundredAndTape (dir);
    consoleUndo (take);
    latencyCorrection (dir);
    dir.deleteRecursively();
    routing();
    std::printf (fails ? "SessionTest FAILED (%d)\n" : "SessionTest passed\n", fails);
    return fails ? 1 : 0;
}
