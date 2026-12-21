// Sessions: save a console with sections, strip settings, an IR insert, an edited take and a cord, open it into a
// fresh console, and check everything came back. Then route a channel through the aux sends and buses.
#include <JuceHeader.h>
#include "app/Session.h"
#include "app/TrackClipboard.h"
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
    dir.deleteRecursively();
    routing();
    std::printf (fails ? "SessionTest FAILED (%d)\n" : "SessionTest passed\n", fails);
    return fails ? 1 : 0;
}
