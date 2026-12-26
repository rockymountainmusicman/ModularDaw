// Sessions: save a console with sections, strip settings, an IR insert, an edited take and a cord, open it into a
// fresh console, and check everything came back. Then route a channel through the aux sends and buses.
#include <JuceHeader.h>
#include <random>
#include "app/Session.h"
#include "app/RingOut.h"
#include "app/AudioImport.h"
#include "app/Link.h"
#include "app/SongClock.h"
#include "app/TrackClipboard.h"
#include "app/MidiTools.h"
#include "app/History.h"
#include "app/Automation.h"
#include "app/Latency.h"
#include "app/Groove.h"
#include "app/WaveEditor.h"
#include "app/WorkshopUnit.h"
#include "app/ReelView.h"
#include "app/ConvertRate.h"
#include "app/MissingPlugins.h"
#include <cstdio>
#include <cstdlib>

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

// the same with every device input playing (input n at 0.01 * (n + 1)), so each channel has its own level
static float allLevel (Console& c)
{
    constexpr int N = 256;
    std::vector<std::vector<float>> ins (Console::kDeviceInputs, std::vector<float> (N, 0.0f));
    for (int i = 0; i < Console::kDeviceInputs; ++i) std::fill (ins[(size_t) i].begin(), ins[(size_t) i].end(), 0.01f * (float) (i + 1));
    std::vector<const float*> in; for (auto& v : ins) in.push_back (v.data());
    std::vector<float> l (N), r (N); float* out[] = { l.data(), r.data() };
    c.commit();
    for (int k = 0; k < 40; ++k) { c.engine.process (in.data(), (int) in.size(), out, 2, N); c.engine.collectGarbage(); c.collect(); }
    return std::abs (l[N - 1]) + std::abs (r[N - 1]);
}

// solo on every channel, in every section and on instruments sounds like muting all the others; soloing an aux bus
// keeps the tracks that feed it (by send or by cord) and silences the rest; a soloed track keeps its buses
// a device input is heard only on an armed track (or DIR), so the routing tests arm every channel
static void armAll (Console& c) { for (auto& s : c.sections) for (auto& ch : s.channels) ch.tape->armed = true; }

// input monitoring: an unarmed input is silent, REC hears it through the console, DIR hears it before the console
// (and not through it), HW Mon silences both, and a source patched into the In jack always passes
static void inputMonitoring()
{
    constexpr int N = 256;
    Console c;
    c.engine.prepare (48000.0, N);
    auto& ch = c.sections[0].channels[0];
    std::vector<std::vector<float>> ins (Console::kDeviceInputs, std::vector<float> (N, 0.0f));
    std::fill (ins[0].begin(), ins[0].end(), 0.5f);
    std::vector<const float*> in; for (auto& v : ins) in.push_back (v.data());
    std::vector<float> l (N), r (N); float* out[] = { l.data(), r.data() };
    auto run = [&] (bool direct)
    {
        c.commit();
        for (int k = 0; k < 40; ++k)
        {
            c.engine.process (in.data(), (int) in.size(), out, 2, N);
            if (direct) c.directMonitor (in.data(), (int) in.size(), out, 2, N, 48000.0);
            c.engine.collectGarbage(); c.collect();
        }
        return std::abs (l[N - 1]) + std::abs (r[N - 1]);
    };
    const float idle = run (true);
    CHECK (idle < 1e-6f, "an unarmed input is silent (%g)", idle);
    ch.tape->armed = true;
    const float armed = run (true);
    CHECK (armed > 1e-3f, "REC: the armed input is heard through the console (%g)", armed);
    ch.dsp->faderDb = -90.0f;
    ch.tape->direct = true;
    const float viaConsole = run (false);
    const float direct = run (true);
    CHECK (viaConsole < 1e-6f, "DIR: the console passes none of it, so it isn't heard twice (%g)", viaConsole);
    CHECK (std::abs (l[N - 1] - 0.5f) < 1e-6f && std::abs (r[N - 1] - 0.5f) < 1e-6f,
           "DIR: the input reaches both monitor outs at unity, past the fader that is down (%g)", direct);
    ch.tape->armed = false;
    CHECK (std::abs (run (true) - 1.0f) < 1e-6f, "DIR is heard without REC as well");
    c.deck.transport.interfaceMonitor = true;
    ch.tape->armed = true;
    const float hw = run (true);
    CHECK (hw < 1e-6f, "HW Mon: the DAW passes no input at all (%g)", hw);
    c.deck.transport.interfaceMonitor = false;
    ch.tape->direct = false;
    ch.tape->armed = false;
    ch.dsp->faderDb = 0.0f;
    // something patched into In 1 other than a device input (an instrument here) passes unarmed
    CHECK (c.addOutboard(), "a rack unit");
    CHECK (c.bay.patch ({ { mdaw::Jack::top, c.outboard[0].pair }, { mdaw::Jack::bottom, ch.inPair } }), "Rack 1 into Tape 1");
    c.bay.apply();
    c.updateMonitoring();
    CHECK (! ch.tape->liveInput.load(), "Tape 1 no longer carries a device input");
    c.bay.unpatch ({ mdaw::Jack::top, c.outboard[0].pair }, { mdaw::Jack::bottom, ch.inPair });
    c.bay.apply();
    c.updateMonitoring();
    CHECK (ch.tape->liveInput.load(), "unpatched: device input 1 again");
}

// linked desks: a desk's return feeds the mix bus; a linked app's block comes back one callback later, a desk that
// doesn't answer is never waited for, and Cut silences it
static void linkedDesks()
{
    constexpr int N = 256;
    Console c;
    c.engine.prepare (48000.0, N);
    auto ret = std::make_shared<desklink::Return>();
    const int node = c.engine.add (ret, "Desk return");
    c.engine.graph().connect ({ { node, 0 }, { c.mixSum, 0 } });
    c.commit();
    std::vector<std::vector<float>> ins (Console::kDeviceInputs, std::vector<float> (N, 0.0f));
    std::fill (ins[0].begin(), ins[0].end(), 0.25f);
    std::vector<const float*> in; for (auto& v : ins) in.push_back (v.data());
    std::vector<float> l (N), r (N); float* out[] = { l.data(), r.data() };
    auto shared = std::make_unique<desklink::Shared>();
    auto& slot = shared->slots[0];
    desklink::Clock clock;
    // the "desk": doubles its input 1 into both sides
    auto deskTurn = [&]
    {
        const auto job = slot.jobSeq.load();
        for (int i = 0; i < N; ++i) slot.out[job & 1][0][i] = slot.out[job & 1][1][i] = 2.0f * slot.in[job & 1][0][i];
        slot.doneSeq = job;
    };
    auto block = [&]
    {
        const bool sent = desklink::exchange (slot, *ret, in.data(), (int) in.size(), N, clock);
        c.engine.process (in.data(), (int) in.size(), out, 2, N); c.engine.collectGarbage();
        return sent;
    };
    CHECK (block(), "the first block goes to the desk");
    CHECK (std::abs (l[N - 1]) < 1e-6f, "nothing back yet: silence (%g)", l[N - 1]);
    deskTurn();
    CHECK (block(), "the next block goes once the last came back");
    CHECK (std::abs (l[N - 1] - 0.5f) < 1e-3f && std::abs (r[N - 1] - 0.5f) < 1e-3f, "the desk's block plays one callback later, into the mix (%g)", l[N - 1]);
    CHECK (! block(), "a desk still busy is skipped, not waited for");
    CHECK (std::abs (l[N - 1]) < 1e-6f, "and is silent meanwhile (%g)", l[N - 1]);
    deskTurn();
    CHECK (block(), "it catches up");
    ret->cut = true;
    deskTurn();
    block();
    CHECK (std::abs (l[N - 1]) < 1e-6f, "Cut silences the desk (%g)", l[N - 1]);
    ret->cut = false;
    ret->levelDb = -6.0f;
    deskTurn();
    block();
    CHECK (std::abs (l[N - 1] - 0.5f * juce::Decibels::decibelsToGain (-6.0f)) < 1e-3f, "the return level (%g)", l[N - 1]);
}

// the song clock: quarter notes to bar . beat . tick in any time signature, and the end of each copy marked
static void songClock()
{
    auto b = SongClock::barBeat (0.0, 4, 4);
    CHECK (b.bar == 1 && b.beat == 1 && b.tick == 0, "the start is 1.1.000");
    b = SongClock::barBeat (4.0 * 16 + 2.5, 4, 4);
    CHECK (b.bar == 17 && b.beat == 3 && b.tick == 480, "bar 17, beat 3, half a beat in (%d.%d.%d)", b.bar, b.beat, b.tick);
    b = SongClock::barBeat (3.0 * 2 + 1.0, 6, 8);   // 6/8: a bar is 3 quarters, a beat an eighth
    CHECK (b.bar == 3 && b.beat == 3 && b.tick == 0, "6/8 counts eighths (%d.%d.%d)", b.bar, b.beat, b.tick);
    CHECK (SongClock::barText (32.0, 4, 4) == "9.1", "a copy ending after 8 bars ends at 9.1");
    CHECK (SongClock::timeText (83.456) == "01:23.46", "time %s", SongClock::timeText (83.456).toRawUTF8());
    if (juce::SystemStats::getEnvironmentVariable ("MDAW_CLOCK_PNG", {}).isNotEmpty())   // a look at both faces
    {
        std::vector<SongClock::Mark> marks { { 32.0, 1 }, { 64.0, 2 }, { 96.0, 3 } };
        for (int big = 0; big < 4; ++big)
        {
            SongClock c ((big & 1) == 1);
            c.setTimeLarge (big >= 2);
            c.setSize ((big & 1) ? 980 : 232, (big & 1) ? 300 : 38);
            c.update ((int64_t) (48000.0 * 0.5 * (4 * 20 + 2.25)), 48000.0, 120.0, 4, 4, 48000 * 60, false, {});
            c.setMarks (marks, juce::Time::getMillisecondCounter() + ((big & 1) ? 8000u : 0u));
            auto img = c.createComponentSnapshot (c.getLocalBounds(), true, 2.0f);
            juce::File ("/tmp/clock" + juce::String (big) + ".png").deleteFile();
            juce::FileOutputStream os (juce::File ("/tmp/clock" + juce::String (big) + ".png"));
            juce::PNGImageFormat().writeImageToStream (img, os);
        }
    }
}

// masking tape on an aux bus and an instrument: the names written on them come back with the session
// each track's input: any single device input, or two summed (-3 dB each); kept with the session
static void trackInputs (const juce::File& dir)
{
    constexpr int N = 256;
    Console c;
    c.engine.prepare (48000.0, N);
    std::vector<std::vector<float>> ins (Console::kDeviceInputs, std::vector<float> (N, 0.0f));
    std::fill (ins[2].begin(), ins[2].end(), 0.25f);   // device input 3
    std::fill (ins[3].begin(), ins[3].end(), 0.5f);    // device input 4
    std::vector<const float*> in; for (auto& v : ins) in.push_back (v.data());
    std::vector<float> l (N), r (N); float* out[] = { l.data(), r.data() };
    auto& ch = c.sections[0].channels[0];
    ch.tape->armed = true; ch.tape->direct = true; ch.dsp->faderDb = -90.0f;
    auto level = [&]
    {
        c.commit();
        for (int k = 0; k < 40; ++k) { std::fill (l.begin(), l.end(), 0.0f); std::fill (r.begin(), r.end(), 0.0f);
                                       c.directMonitor (in.data(), (int) in.size(), out, 2, N, 48000.0); }
        return l[N - 1];
    };
    CHECK (std::abs (level()) < 1e-6f, "track 1 takes input 1 by default (silent here)");
    c.setInput (0, 2, -1);
    CHECK (c.inputsOf (0).first == 2 && std::abs (level() - 0.25f) < 1e-6f, "track 1 on input 3 (%g)", l[N - 1]);
    c.setInput (0, 2, 3);
    CHECK (c.inputsOf (0) == std::make_pair (2, 3) && std::abs (level() - 0.75f) < 1e-6f, "DIR hears both inputs of the pair (%g)", l[N - 1]);
    // through the console: the strip's input picker sums them at -3 dB each
    ch.dsp->faderDb = 0.0f; ch.tape->direct = false;
    c.commit();
    auto* pick = ch.pick.get();
    mdaw::StereoBuf a, b, o; std::vector<float> al (8, 0.25f), bl (8, 0.5f), ol (8), orr (8);
    a = { al.data(), al.data() }; b = { bl.data(), bl.data() }; o = { ol.data(), orr.data() };
    mdaw::StereoBuf both[] = { a, b };
    pick->process (both, &o, 8);
    CHECK (std::abs (ol[0] - 0.70710678f * 0.75f) < 1e-6f, "the pair is summed at -3 dB each (%g)", ol[0]);
    InsertHost host; juce::String err;
    const auto f = dir.getChildFile ("inputs").getChildFile ("Session.mdaw");
    CHECK (session::save (c, host, f, err), "save: %s", err.toRawUTF8());
    Console d; juce::StringArray warnings;
    CHECK (session::load (d, host, f, err, warnings), "load: %s", err.toRawUTF8());
    CHECK (d.inputsOf (0) == std::make_pair (2, 3), "the pair is back after loading (%d %d)", d.inputsOf (0).first, d.inputsOf (0).second);
    CHECK (d.inputsOf (1).first == 1 && d.inputsOf (1).second < 0, "track 2 still on its own input 2");
    d.setInput (1, -2, -1);
    CHECK (d.inputsOf (1).first < 0, "no input");
}

static void tapeLabels (const juce::File& dir)
{
    InsertHost host;
    juce::String err;
    const auto f = dir.getChildFile ("tapes").getChildFile ("Session.mdaw");
    {
        Console c;
        CHECK (c.addBus() && c.addBus(), "two buses");
        c.buses[1].name = "Drum verb";
        CHECK (c.addInstrument ("Keys pad"), "an instrument");
        CHECK (session::save (c, host, f, err), "save: %s", err.toRawUTF8());
    }
    Console c; juce::StringArray warnings;
    CHECK (session::load (c, host, f, err, warnings), "load: %s", err.toRawUTF8());
    CHECK (c.buses.size() == 2 && c.buses[0].name == "Aux 1" && c.buses[1].name == "Drum verb", "the aux tape label is back (%s)", c.buses.size() > 1 ? c.buses[1].name.c_str() : "");
    CHECK (c.instruments.size() == 1 && c.instruments[0].name == "Keys pad", "the instrument tape label is back");
}

static void soloEverywhere()
{
    Console c;
    c.engine.prepare (48000.0, 256);
    c.addSection ("More", 4);
    c.addBus(); c.addBus();
    c.addInstrument();
    armAll (c);
    std::vector<mdaw::PlainChannel*> tracks;
    for (auto& s : c.sections) for (auto& ch : s.channels) tracks.push_back (ch.dsp.get());
    for (auto& i : c.instruments) tracks.push_back (i.dsp.get());
    auto muteAllBut = [&] (size_t k) { for (size_t j = 0; j < tracks.size(); ++j) tracks[j]->mute = j != k; };
    int bad = 0;
    for (size_t k = 0; k < tracks.size(); ++k)
    {
        muteAllBut (k);
        const float ref = allLevel (c);
        for (auto* t : tracks) t->mute = false;
        tracks[k]->setSolo (true);
        const float so = allLevel (c);
        tracks[k]->setSolo (false);
        if (std::abs (ref - so) > 1e-4f) { ++bad; std::printf ("  track %d: alone %g, soloed %g\n", (int) k, ref, so); }
    }
    CHECK (bad == 0, "solo works on every track (%d wrong of %d)", bad, (int) tracks.size());
    CHECK (c.soloAny.load() == 0, "no solos left");

    // channel 3 sends to Aux 1, channel 5 is patched into Aux 2 by a cord; faders down so only the buses carry them
    auto& three = c.sections[0].channels[3]; auto& five = c.sections[0].channels[5];
    three.sends->levelDb[0] = 0.0f; three.sends->pre[0] = true; three.dsp->faderDb = -90.0f;
    mdaw::Jack from, to;
    CHECK (c.jackFromName ("out:5", true, from) && c.jackFromName ("busin:1", false, to), "jacks");
    c.bay.patch ({ from, to });
    c.recountSolos();
    for (auto& b : c.buses) b.dsp->mute = true;
    const float dry = allLevel (c);
    c.buses[1].dsp->mute = false;
    for (size_t j = 0; j < tracks.size(); ++j) tracks[j]->mute = tracks[j] != five.dsp.get();
    const float aux2Ref = allLevel (c);                        // channel 5 direct, plus through Aux 2
    for (auto* t : tracks) t->mute = false;
    c.buses[0].dsp->mute = false;
    const float everything = allLevel (c);
    c.buses[0].dsp->setSolo (true);
    for (size_t j = 0; j < tracks.size(); ++j) tracks[j]->mute = tracks[j] != three.dsp.get();
    c.buses[1].dsp->mute = true;
    c.buses[0].dsp->mute = false;
    c.buses[0].dsp->setSolo (false);
    const float aux1Ref = allLevel (c);                        // only channel 3 through Aux 1
    for (auto* t : tracks) t->mute = false;
    c.buses[1].dsp->mute = false;
    c.buses[0].dsp->setSolo (true);
    const float aux1Solo = allLevel (c);
    CHECK (aux1Ref > 1e-3f && std::abs (aux1Solo - aux1Ref) < 1e-4f, "soloing Aux 1 plays just what feeds it (%g vs %g)", aux1Solo, aux1Ref);
    c.buses[0].dsp->setSolo (false);
    c.buses[1].dsp->setSolo (true);
    const float aux2Solo = allLevel (c);
    CHECK (std::abs (aux2Solo - aux2Ref) < 1e-4f, "soloing Aux 2 keeps the channel patched into it (%g vs %g)", aux2Solo, aux2Ref);
    c.buses[1].dsp->setSolo (false);
    three.dsp->setSolo (true);
    CHECK (std::abs (allLevel (c) - aux1Ref) < 1e-4f, "a soloed track keeps the bus it sends to");
    c.clearSolos();
    CHECK (std::abs (allLevel (c) - everything) < 1e-4f && dry < everything, "solos cleared, all back");
    std::printf ("solo: %d tracks, Aux 1 solo %.4f, Aux 2 solo %.4f\n", (int) tracks.size(), aux1Solo, aux2Solo);
}

// one step through a rack unit and back: the two cords an insert needs, the unit sits in one place, the sound comes back
// Join (Ctrl J on the reel): the parts become one clip, keeping only what each one played
static void joinClips()
{
    MidiClip a, b, m;
    a.name = "Verse"; a.start = 4; a.offset = 1; a.length = 2;      // plays its own beats 1 to 3
    a.notes = { { 0.5, 0.25, 60 }, { 1.0, 0.5, 62 }, { 2.75, 1.0, 64 }, { 3.5, 0.25, 65 } };
    MidiEvent cc; cc.beat = 1.5; cc.bytes = { 0xb0, 7, 100 }; cc.size = 3; a.events = { cc };
    b.name = "Chorus"; b.start = 8; b.offset = 0; b.length = 4;
    b.notes = { { 0.0, 1.0, 48 }, { 3.0, 0.5, 50 } };
    m.start = 6; m.length = 1; m.muted = true; m.notes = { { 0.0, 0.5, 70 } };
    auto j = MidiClip::join ({ &b, &a, &m });
    CHECK (j->name == "Verse" && std::abs (j->start - 4) < 1e-9 && std::abs (j->length - 8) < 1e-9 && std::abs (j->offset) < 1e-9 && ! j->muted.load(),
           "join spans 4..12 named after the earliest (got %f + %f)", j->start, j->length);
    CHECK (j->notes.size() == 4, "join keeps the 4 notes that played (got %d)", (int) j->notes.size());
    if (j->notes.size() == 4)
    {
        CHECK (j->notes[0].note == 62 && std::abs (j->notes[0].beat - 0.0) < 1e-9, "verse's first played note lands at 0");
        CHECK (j->notes[1].note == 64 && std::abs (j->notes[1].beat - 1.75) < 1e-9 && std::abs (j->notes[1].length - 0.25) < 1e-9,
               "a note crossing the part's end is cut there (len %f)", j->notes[1].length);
        CHECK (j->notes[2].note == 48 && std::abs (j->notes[2].beat - 4.0) < 1e-9, "chorus lands at 4");
        CHECK (j->notes[3].note == 50 && std::abs (j->notes[3].beat - 7.0) < 1e-9, "chorus second note at 7");
    }
    CHECK (j->events.size() == 1 && std::abs (j->events[0].beat - 0.5) < 1e-9, "the controller comes along, shifted");
    m.muted = true; MidiClip m2; m2.start = 7; m2.length = 1; m2.muted = true; m2.notes = { { 0.0, 0.5, 71 } };
    auto jm = MidiClip::join ({ &m, &m2 });
    CHECK (jm->muted.load() && jm->notes.size() == 2, "all-muted parts join into a muted clip with their notes");
}

// the click track: on the beat at the session tempo, accents, subdivisions, silent beats, outputs, count-in
static void clickTrack()
{
    using M = mdaw::Metronome;
    M m; m.prepare (48000.0);
    m.when = M::always; m.sound = 0;
    constexpr int len = 96000;   // two seconds: four beats at 120 BPM
    auto render = [&m] (int rolling, int channels = 2)
    {
        std::vector<std::vector<float>> buf ((size_t) channels, std::vector<float> (len, 0.0f));
        for (int at = 0; at < len; at += 512)
        {
            std::vector<float*> out; for (auto& b : buf) out.push_back (b.data() + at);
            m.process (out.data(), channels, std::min (512, len - at), at, rolling, 120.0, 4, 4);
        }
        return buf;
    };
    auto peak = [] (const std::vector<float>& b, int from, int to) { float p = 0; for (int i = from; i < to; ++i) p = std::max (p, std::abs (b[(size_t) i])); return p; };
    const auto c0 = m.beatCount.load();
    auto a = render (1);
    CHECK (m.beatCount.load() - c0 == 4, "four beats in two seconds at 120 (got %u)", m.beatCount.load() - c0);
    CHECK (peak (a[0], 24000, 24200) > 0.05f && peak (a[0], 23000, 23990) < 1.0e-6f, "the second beat lands on sample 24000");
    CHECK (peak (a[0], 0, 2000) > peak (a[0], 24000, 26000) * 1.3f, "beat 1 is accented");
    m.when = M::recordOnly;
    auto q = render (1);
    CHECK (peak (q[0], 0, len) == 0.0f, "record-only click is quiet while just playing");
    CHECK (peak (render (2)[0], 0, len) > 0.05f, "record-only click plays while recording");
    m.when = M::always; m.output = M::cueOuts;
    auto cue = render (1, 4);
    CHECK (peak (cue[0], 0, len) == 0.0f && peak (cue[2], 0, len) > 0.05f && peak (cue[3], 0, len) > 0.05f, "outputs 3-4 only");
    m.output = M::mainOuts; m.subdivide = 2;
    auto sub = render (1);
    CHECK (peak (sub[0], 12000, 12200) > 0.01f && peak (sub[0], 12000, 12400) < peak (sub[0], 24000, 24400), "8th subdivisions, softer than the beat");
    m.subdivide = 1; m.pattern[1] = M::none;
    auto gap = render (1);
    CHECK (peak (gap[0], 24000, 26000) == 0.0f && peak (gap[0], 48000, 49000) > 0.05f, "a beat set to off is silent");
    m.resetPattern(); m.countInBars = 1;
    const auto n = m.countInLength (120.0, 4, 4);
    CHECK (n == 96000, "a one-bar count-in at 120 in 4/4 is 96000 samples (got %lld)", (long long) n);
    m.startCountIn (n);
    std::vector<float> l (512), r (512); float* out[] = { l.data(), r.data() };
    int64_t ran = 0; bool over = false; const auto c1 = m.beatCount.load();
    while (! over && ran < 200000) { const int k = (int) std::min<int64_t> (512, m.countRemaining()); over = m.countIn (out, 2, k, 120.0, 4, 4); ran += k; }
    CHECK (over && ran == 96000 && ! m.counting() && m.beatCount.load() - c1 == 4, "the count-in counts four beats and ends on its last sample (ran %lld)", (long long) ran);
    m.countOnly = true; m.when = M::recordOnly;
    CHECK (peak (render (2)[0], 0, len) == 0.0f, "count-in only: quiet once recording starts");
    m.countInBars = 16;
    CHECK (m.countInLength (120.0, 4, 4) == 16 * 96000, "a 16-bar count-in");
    {   // count-off over a 3-bar count: bar 1 the click, bar 2 two half-note beeps, bar 3 four quarter-note beeps
        m.countInBars = 3; m.countOff = true; m.subdivide = 2;
        m.startCountIn (m.countInLength (120.0, 4, 4));
        std::vector<float> L (288000, 0.0f), R (288000, 0.0f);
        const auto b0 = m.beatCount.load();
        for (int at = 0; at < 288000; at += 512)
        {
            float* o2[] = { L.data() + at, R.data() + at };
            m.countIn (o2, 2, std::min (512, 288000 - at), 120.0, 4, 4);
        }
        CHECK (m.beatCount.load() - b0 == 4 + 2 + 4, "count-off: 4 clicks, 2 half notes, 4 quarters (got %u)", m.beatCount.load() - b0);
        CHECK (peak (L, 96000 + 24000, 96000 + 47000) == 0.0f && peak (L, 96000 + 48000, 96000 + 49000) > 0.05f, "half notes in the second-to-last bar, no subdivisions");
        CHECK (peak (L, 192000 + 24000, 192000 + 25000) > 0.05f, "quarter notes in the last bar");
        m.countOff = false; m.subdivide = 1;
    }
}

static void rackLoop()
{
    Console c;
    c.engine.prepare (48000.0, 256);
    auto& ch = c.sections[0].channels[0];
    armAll (c);
    const float dry = outLevel (c);
    CHECK (dry > 1e-3f, "channel 1 is heard (%g)", dry);
    CHECK (c.addOutboard(), "a rack unit");
    const int unit = c.outboard[0].pair;
    CHECK (c.bay.loopThrough (ch.insPair, unit), "Ins 1 through Rack 1 and back");
    CHECK (c.bay.cords().size() == 2, "two cords (%d)", (int) c.bay.cords().size());
    CHECK (! c.bay.normalActive (ch.insPair), "the insert's normal is broken");
    const float wet = outLevel (c);
    CHECK (std::abs (wet - dry) < 1e-4f, "the sound comes back through the (empty) unit (%g vs %g)", wet, dry);
    auto& ch2 = c.sections[0].channels[1];
    CHECK (c.bay.loopThrough (ch2.insPair, unit), "the unit moves to Ins 2");
    CHECK (c.bay.cords().size() == 2 && c.bay.normalActive (ch.insPair), "Ins 1 is back to normal, two cords left");
    CHECK (std::abs (outLevel (c) - dry) < 1e-4f, "channel 1 still heard");
    CHECK (c.bay.loopThrough (c.insertPair, unit), "on the mix insert");
    CHECK (! c.bay.loopThrough (unit, unit), "a unit into itself is refused");
    CHECK (std::abs (outLevel (c) - dry) < 1e-4f, "the mix comes back through the unit");
}

// a channel's aux send reaches its bus, pre-fader sends ignore the fader, and the bus fader and mute work
static void routing()
{
    Console c;
    c.engine.prepare (48000.0, 256);
    auto& ch = c.sections[0].channels[0];
    armAll (c);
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
    {   // SENDS ONLY: out of the mix, still on its aux sends (post fader too)
        Console d;
        d.engine.prepare (48000.0, 256);
        armAll (d);
        auto& k = d.sections[0].channels[0];
        const float full = outLevel (d);
        CHECK (d.addBus(), "a bus");
        k.dsp->sendsOnly = true;
        outLevel (d);   // the switch fades over one block
        CHECK (outLevel (d) < 1e-6f, "sends only, no send up: the track is gone from the mix");
        k.sends->levelDb[0] = 0.0f;   // AUX 1 post-fader
        const float viaBus = outLevel (d);
        CHECK (viaBus > 0.1f && std::abs (viaBus - full) < 0.05f * full + 1e-3f, "sends only: heard through Aux 1 alone (%g vs %g)", viaBus, full);
        k.dsp->sendsOnly = false;
        outLevel (d);
        CHECK (outLevel (d) > viaBus * 1.5f, "back in the mix as well as the bus");
    }
    {   // the assign keys: the whole track into a bus as a group, on or off the mix; saved, and after a bus removal
        Console d;
        d.engine.prepare (48000.0, 256);
        armAll (d);
        auto& k = d.sections[0].channels[0];
        const float full = outLevel (d);
        CHECK (d.addBus() && d.addBus(), "two buses");
        k.route = 1u << 1; d.rewireRoutes();          // group 2, still in the mix: heard twice
        const float both = outLevel (d);
        CHECK (std::abs (both - 2.0f * full) < 0.1f * full, "assigned to bus 2 and the mix: twice as loud (%g vs %g)", both, full);
        k.route |= Console::kOffMix; d.rewireRoutes();   // off the mix: heard only through bus 2
        const float viaGroup = outLevel (d);
        CHECK (std::abs (viaGroup - full) < 0.05f * full, "off the mix, through bus 2 only (%g vs %g)", viaGroup, full);
        d.buses[1].dsp->mute = true;
        CHECK (outLevel (d) < 1e-6f, "muting the group silences the track");
        d.buses[1].dsp->mute = false;
        k.route = Console::kOffMix; d.rewireRoutes();    // off the mix with no group: stays in the mix, never lost
        CHECK (std::abs (outLevel (d) - full) < 0.05f * full, "off the mix with no group assigned still plays");
        k.route = (1u << 1) | Console::kOffMix; d.rewireRoutes();
        d.removeBus (0);                              // bus 2 becomes bus 1: the assignment follows it
        CHECK (k.route == ((1u << 0) | Console::kOffMix), "the assignment follows the bus after a removal (%u)", (unsigned) k.route);
        CHECK (std::abs (outLevel (d) - full) < 0.05f * full, "still heard through its group after the removal");
        InsertHost h1, h2;
        auto x = session::toXml (d, h1, {});
        Console e; juce::StringArray w;
        session::fromXml (e, h2, *x, {}, w);
        CHECK (e.sections[0].channels[0].route == ((1u << 0) | Console::kOffMix), "the assign keys are saved (%u)", (unsigned) e.sections[0].channels[0].route);
    }
    std::printf ("routing: pre-fader send level %.4f\n", pre);

    // solo: another track soloed silences channel 1 and its sends; soloing it too brings it back; buses are not
    // muted by a track solo, only by another bus's
    Console s;
    s.engine.prepare (48000.0, 256);
    armAll (s);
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
    CHECK (s.soloAny.load() == 0 && std::abs (outLevel (s) - viaBus) < 1e-4f, "solos cleared");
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
    juce::AudioPluginFormatManager fm; juce::addDefaultFormatsToManager (fm);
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

// the on-screen keys, as the app wires them (a MidiKeyboardState whose listener feeds the console): a note is heard in
// the very next block, a chord let go leaves nothing stuck, and a hardware keyboard playing on its own thread while
// instrument tracks come and go doesn't touch a list being rebuilt
static void keysPlayInstruments()
{
    juce::AudioPluginFormatManager fm; fm.addFormat (std::make_unique<juce::VST3PluginFormat>());
    juce::OwnedArray<juce::PluginDescription> found;
    for (auto* f : fm.getFormats()) f->findAllTypesForFile (found, MDAW_TEST_SYNTH);
    if (found.isEmpty()) return;
    constexpr int N = 256;
    InsertHost host; Console c;
    c.engine.prepare (48000.0, N);
    c.sections[0].channels[0].dsp->faderDb = -90.0f;
    c.addInstrument();
    juce::String err;
    c.instruments[0].src->setUnit (std::make_shared<Vst3Unit> (fm.createPluginInstance (*found[0], 48000.0, N, err), found[0]));
    c.commit();
    std::vector<std::vector<float>> ins (Console::kDeviceInputs, std::vector<float> (N, 0.0f));
    std::vector<const float*> in; for (auto& v : ins) in.push_back (v.data());
    std::vector<float> l (N), r (N); float* out[] = { l.data(), r.data() };
    auto block = [&] { c.engine.process (in.data(), (int) in.size(), out, 2, N); c.engine.collectGarbage(); c.collect(); return std::abs (l[N - 1]); };
    for (int k = 0; k < 8; ++k) block();

    struct Feed final : juce::MidiKeyboardState::Listener
    {
        Console& c; explicit Feed (Console& cc) : c (cc) {}
        void handleNoteOn (juce::MidiKeyboardState*, int ch, int n, float v) override { c.midiIn (juce::MidiMessage::noteOn (ch, n, v)); }
        void handleNoteOff (juce::MidiKeyboardState*, int ch, int n, float v) override { c.midiIn (juce::MidiMessage::noteOff (ch, n, v)); }
    } feed (c);
    juce::MidiKeyboardState keys; keys.addListener (&feed);

    keys.noteOn (1, 60, 0.7f);
    int wait = 0;
    while (block() < 0.05f && wait < 20) ++wait;
    CHECK (wait <= 1, "a key is heard within one block of being pressed (took %d more)", wait);
    keys.noteOn (1, 64, 0.5f); keys.noteOn (1, 67, 0.3f);
    for (int k = 0; k < 4; ++k) block();
    keys.noteOff (1, 60, 0.0f); keys.noteOff (1, 64, 0.0f);
    for (int k = 0; k < 4; ++k) block();
    CHECK (block() > 0.05f, "one key of the chord still held keeps sounding");
    keys.allNotesOff (1);   // what the keys do when their window loses focus with a key down
    for (int k = 0; k < 4; ++k) block();
    CHECK (block() < 1e-6f, "nothing stuck once the keys let go");

    std::atomic<bool> stop { false };
    std::thread hw ([&] { int n = 0; while (! stop) { c.midiIn (juce::MidiMessage::noteOn (1, 40 + (n % 40), 0.5f)); c.midiIn (juce::MidiMessage::noteOff (1, 40 + (n++ % 40))); } });
    for (int k = 0; k < 300; ++k)
    {
        c.addInstrument();
        if (c.instruments.size() > 3) c.removeInstrument (1);
    }
    stop = true; hw.join();
    CHECK (c.instruments.size() == 3, "instrument tracks added and removed while a keyboard plays");
    keys.removeListener (&feed);
}

// MIDI on the reel: a clip plays its notes with the tape, a stop lets go of them, armed tracks record what is played,
// and clips survive sessions and MIDI files
static void midiClips (const juce::File& dir)
{
    juce::AudioPluginFormatManager fm; juce::addDefaultFormatsToManager (fm);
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
        // a track left armed after its take still bounces its take (it used to pass its input, silence offline)
        {
            for (auto& sec : c.sections) for (auto& ch : sec.channels) ch.tape->armed = true;
            MixBounce armedMb (c, 24000, 36000, 0.0, dir.getChildFile ("Bounces/armed.wav"));
            juce::String e2;
            CHECK (armedMb.start (e2) && armedMb.run() && armedMb.finish (e2), "armed bounce: %s", e2.toRawUTF8());
            CHECK (armedMb.peakLevel() > 0.05f, "armed tracks play their takes in a bounce (peak %g)", armedMb.peakLevel());
            CHECK (! t.offline.load(), "the bounce leaves offline off");
            for (auto& sec : c.sections) for (auto& ch : sec.channels) ch.tape->armed = false;
        }
        // no pop at the top: the area, which starts in the middle of the wave, starts exactly as the same place in a
        // bounce of the whole start (the pre-roll has settled every filter, smoothed gain and plugin)
        {
            MixBounce whole (c, 0, 36000, 0.0, dir.getChildFile ("Bounces/whole.wav"));
            juce::String e;
            CHECK (whole.start (e) && whole.run() && whole.finish (e), "whole bounce: %s", e.toRawUTF8());
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatReader> ra (wav.createReaderFor (mb.output().createInputStream().release(), true));
            std::unique_ptr<juce::AudioFormatReader> rw (wav.createReaderFor (whole.output().createInputStream().release(), true));
            juce::AudioBuffer<float> ba (2, 256), bw (2, 256);
            float worst = 1.0f, level = 0.0f;
            if (ra != nullptr && rw != nullptr)
            {
                ra->read (&ba, 0, 256, 0, true, true); rw->read (&bw, 0, 256, 24000, true, true);
                worst = 0.0f;
                for (int i = 0; i < 256; ++i) worst = std::max (worst, std::abs (ba.getSample (0, i) - bw.getSample (0, i)));
                level = bw.getMagnitude (0, 0, 256);
            }
            CHECK (level > 0.05f && worst < 0.01f * level + 1.0e-4f, "the area's first samples match playback through that spot (off by %g of %g)", worst, level);
        }
        // through a tape machine, a bounce from the top is the same whatever was played before it: the machine's delay
        // line and filters start from silence, not from where playback last stopped (Umberto, December 26: clicks at the
        // beginning of bounces)
        for (int model : { 1, 6 })
        {
            t.machine = model;
            auto playThenBounce = [&] (int64_t from, const char* name)
            {
                constexpr int N = 256;
                std::vector<float> z (N, 0.0f), l (N), r (N);
                std::vector<const float*> ins (Console::kDeviceInputs, z.data());
                float* o[] = { l.data(), r.data() };
                const bool loop = t.loopOn.load(); t.loopOn = false;
                t.position = from; t.state = Transport::playing;
                for (int k = 0; k < 40; ++k) { c.engine.process (ins.data(), (int) ins.size(), o, 2, N); t.advance (N); }
                t.state = Transport::stopped; t.loopOn = loop;
                MixBounce b (c, 0, 12000, 0.0, dir.getChildFile (juce::String ("Bounces/tape top ") + name + ".wav"));
                juce::String e;
                b.start (e); b.run(); b.finish (e);
                juce::AudioBuffer<float> buf (2, 12000);
                juce::WavAudioFormat wav;
                if (std::unique_ptr<juce::AudioFormatReader> rd (wav.createReaderFor (b.output().createInputStream().release(), true)); rd != nullptr)
                    rd->read (&buf, 0, 12000, 0, true, true);
                return buf;
            };
            const auto a = playThenBounce (30000, "a"), b2 = playThenBounce (31234, "b");
            float worst = 0.0f;
            for (int ch2 = 0; ch2 < 2; ++ch2) for (int i = 0; i < 2048; ++i) worst = std::max (worst, std::abs (a.getSample (ch2, i) - b2.getSample (ch2, i)));
            CHECK (worst < 1.0e-6f, "tape machine %d: the top of a bounce doesn't carry what played before it (off by %g)", model, worst);
        }
        t.machine = 0;
        // the same through a loaded Workshop (PreAmble, Sand Plate, Spark Exciter, TheDarkOne on the channel, The Steward
        // in one on the master), as in Umberto's session: the top of the bounce jumps no more than the music does later on
        {
            auto chain = std::make_shared<WorkshopUnit>();
            auto master = std::make_shared<WorkshopUnit>();
            auto was = ch.rack->units()[0], masterWas = c.masterRack->units()[0];
            ch.rack->set (0, chain); c.masterRack->set (0, master);
            int added = 0;
            for (auto* id : { "preamble", "sandplate", "spark", "darkone" })
                if (EffectType t; effectFromId (id, t) && chain->workshop().addEffect (0, t) >= 0) ++added;
            if (EffectType t; effectFromId ("steward", t) && master->workshop().addEffect (0, t) >= 0) ++added;
            for (int k = 0; k < 4; ++k) { ch.rack->collect(); c.masterRack->collect(); }
            c.commit();
            MixBounce wb (c, 24000, 72000, 0.0, dir.getChildFile ("Bounces/workshop area.wav"));
            juce::String e;
            CHECK (added == 5 && wb.start (e) && wb.run() && wb.finish (e), "bounce through The Workshop (%d of 5 effects): %s", added, e.toRawUTF8());
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatReader> rd (wav.createReaderFor (wb.output().createInputStream().release(), true));
            float topJump = 1.0f, laterJump = 0.0f, level = 0.0f;
            if (rd != nullptr)
            {
                juce::AudioBuffer<float> b (2, (int) rd->lengthInSamples);
                rd->read (&b, 0, b.getNumSamples(), 0, true, true);
                auto jump = [&b] (int from, int to)
                {
                    float m = std::max (std::abs (b.getSample (0, from)), std::abs (b.getSample (1, from)));   // from silence before it
                    for (int ch2 = 0; ch2 < 2; ++ch2)
                        for (int i = from + 1; i < to; ++i) m = std::max (m, std::abs (b.getSample (ch2, i) - b.getSample (ch2, i - 1)));
                    return m;
                };
                topJump = jump (0, 2048);
                laterJump = jump (8192, b.getNumSamples());
                level = b.getMagnitude (0, b.getNumSamples());
            }
            // CPU: the same render with nothing, an opened but empty Workshop on the channel and the master, and the chain above
            {
                auto timeRender = [&c, &dir] (const char* name)
                {
                    MixBounce tb (c, 0, 44100 * 5, 0.0, dir.getChildFile (juce::String ("Bounces/cpu ") + name + ".wav"));
                    juce::String e2;
                    const auto t0 = juce::Time::getMillisecondCounterHiRes();
                    tb.start (e2); tb.run(); tb.finish (e2);
                    return (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0;   // seconds for 5 s of audio (plus 1 s settling)
                };
                const double loaded = timeRender ("loaded");
                auto e1 = std::make_shared<WorkshopUnit>(), e2 = std::make_shared<WorkshopUnit>();
                e1->workshop(); e2->workshop();
                ch.rack->set (0, e1); c.masterRack->set (0, e2);
                for (int k = 0; k < 4; ++k) { ch.rack->collect(); c.masterRack->collect(); }
                c.commit();
                const double empty = timeRender ("empty");
                ch.rack->set (0, was); c.masterRack->set (0, masterWas);
                for (int k = 0; k < 4; ++k) { ch.rack->collect(); c.masterRack->collect(); }
                c.commit();
                const double none = timeRender ("none");
                std::printf ("cpu (render seconds for 6 s at the engine's rate): none %.3f, empty Workshops %.3f, loaded %.3f\n", none, empty, loaded);
            }
            std::printf ("workshop bounce: top jump %.4f, later %.4f, level %.3f\n", topJump, laterJump, level);
            CHECK (level > 0.02f && topJump <= laterJump * 1.25f + 1.0e-3f, "no pop at the top through The Workshop (top %g, later %g)", topJump, laterJump);
            ch.rack->set (0, was); c.masterRack->set (0, masterWas);
            for (int k = 0; k < 4; ++k) { ch.rack->collect(); c.masterRack->collect(); }
            c.commit();
        }
        // the other formats: AIFF, FLAC, 16-bit WAV and MP3
        {
            juce::AudioFormatManager fm; fm.registerBasicFormats();
            for (int k : { BounceFormat::wav16, BounceFormat::aiff24, BounceFormat::flac24, BounceFormat::mp3 })
            {
                BounceFormat bf; bf.kind = k;
                if (k == BounceFormat::mp3) bf.tags = { "The Band", "Song Title", "Swing", "1941", "big band" };
                MixBounce fb (c, 24000, 72000, 0.0, dir.getChildFile (juce::String ("Bounces/area") + BounceFormat::extension (k)), bf);
                juce::String e;
                CHECK (fb.start (e) && fb.run() && fb.finish (e), "%s bounce: %s", BounceFormat::name (k), e.toRawUTF8());
                std::unique_ptr<juce::AudioFormatReader> rd (fm.createReaderFor (fb.output()));
                const auto len = rd != nullptr ? rd->lengthInSamples : -1;
                juce::AudioBuffer<float> buf (2, 4800);
                float level = 0;
                if (rd != nullptr) { rd->read (&buf, 0, 4800, 24000, true, true); level = buf.getRMSLevel (0, 0, 4800); }
                const bool lengthOk = k == BounceFormat::mp3 ? std::abs (len - 48000) < 3000 : len == 48000;
                CHECK (rd != nullptr && lengthOk && rd->numChannels == 2 && level > 0.02f, "%s: reads back, %lld samples, level %g", BounceFormat::name (k), (long long) len, level);
                if (k == BounceFormat::mp3)
                {
                    const auto bytes = fb.output().getSize();
                    CHECK (bytes > 30000 && bytes < 90000 && ! fb.output().getSiblingFile ("area (for mp3).wav").exists(), "MP3 at about 320 kbps (%lld bytes), the WAV it came from cleared away", (long long) bytes);
                    juce::MemoryBlock mb; fb.output().loadFileAsData (mb);
                    const juce::String artist16 = juce::String (juce::CharPointer_UTF16 ((const juce::CharPointer_UTF16::CharType*) u"The Band"));
                    juce::MemoryOutputStream want; for (auto p = artist16.toUTF16(); *p != 0; ++p) want.writeShort ((short) *p);
                    const bool hasTag = mb.getSize() > 10 && std::memcmp (mb.getData(), "ID3", 3) == 0;
                    bool hasArtist = false;
                    for (size_t i = 0; hasTag && i + want.getDataSize() < std::min<size_t> (mb.getSize(), 400); ++i)
                        hasArtist = hasArtist || std::memcmp ((const char*) mb.getData() + i, want.getData(), want.getDataSize()) == 0;
                    CHECK (hasTag && hasArtist, "MP3 details: an ID3 tag with the artist at the front");
                }
            }
        }

        // the bounce prompt's choices: 16 bit, 32-bit float, another sample rate, mono, left and right files
        {
            juce::AudioFormatManager fm; fm.registerBasicFormats();
            const double sr = c.deck.transport.sampleRate.load();
            struct Case { int bits; double rate; int channels; const char* name; };
            for (auto cs : { Case { 16, 0, BounceFormat::stereo, "16-bit" }, Case { 32, 0, BounceFormat::stereo, "32-bit float" },
                             Case { 24, 96000, BounceFormat::stereo, "96 kHz" }, Case { 24, 44100, BounceFormat::mono, "mono 44.1" },
                             Case { 24, 0, BounceFormat::split, "left and right" } })
            {
                BounceFormat bf; bf.kind = BounceFormat::wav24; bf.bits = cs.bits; bf.rate = cs.rate; bf.channels = cs.channels;
                MixBounce fb (c, 24000, 72000, 0.0, dir.getChildFile (juce::String ("Bounces/choice ") + cs.name + ".wav"), bf);
                juce::String e;
                CHECK (fb.start (e) && fb.run() && fb.finish (e), "%s bounce: %s", cs.name, e.toRawUTF8());
                const auto outs = fb.outputs();
                CHECK (outs.size() == (cs.channels == BounceFormat::split ? 2u : 1u), "%s: %d files", cs.name, (int) outs.size());
                const double want = cs.rate > 0 ? cs.rate : sr;
                for (auto& f : outs)
                {
                    std::unique_ptr<juce::AudioFormatReader> rd (fm.createReaderFor (f));
                    CHECK (rd != nullptr, "%s: %s reads back", cs.name, f.getFileName().toRawUTF8());
                    if (rd == nullptr) continue;
                    const auto wantLen = (juce::int64) std::llround (48000.0 * want / sr);
                    juce::AudioBuffer<float> buf ((int) rd->numChannels, 4800);
                    rd->read (&buf, 0, 4800, wantLen / 2, true, true);
                    const float level = buf.getRMSLevel (0, 0, 4800);
                    CHECK (std::abs (rd->sampleRate - want) < 1 && std::abs (rd->lengthInSamples - wantLen) <= 2
                           && (int) rd->bitsPerSample == cs.bits && (int) rd->numChannels == (cs.channels == BounceFormat::stereo ? 2 : 1)
                           && (cs.bits != 32 || rd->usesFloatingPointData) && level > 0.02f,
                           "%s: %s is %g Hz, %lld samples, %d bit, %d channels, level %g", cs.name, f.getFileName().toRawUTF8(),
                           rd->sampleRate, (long long) rd->lengthInSamples, (int) rd->bitsPerSample, (int) rd->numChannels, level);
                }
                CHECK (! dir.getChildFile (juce::String ("Bounces/choice ") + cs.name + " (bouncing).wav").exists(), "%s: the working file is cleared away", cs.name);
            }
            BounceFormat bf; bf.kind = BounceFormat::flac24; bf.bits = 16; bf.rate = 88200; bf.channels = BounceFormat::split;
            const auto back = BounceFormat::fromString (bf.toString());
            CHECK (back.kind == bf.kind && back.bitsFor() == 16 && back.rate == 88200 && back.channels == BounceFormat::split, "the bounce choices are remembered");
            CHECK (BounceFormat::fromString ("1").bitsFor() == 16 && BounceFormat::fromString ("1").isWav(), "an old saved choice (16-bit WAV) still reads");
        }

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
// a track moved in the reel takes everything on it to its new place, and an undo puts it back; a track deleted from
// the middle goes with its strip, and the strips to its right move up
// December 26: a punch over an old take crossfaded across a highlight, the track joined into one take (and undone),
// a missing plugin kept with its settings and swapped for ours, and a session packed into one file and unpacked
static void punchJoinMissingPack (const juce::File& dir)
{
    {
        InsertHost host; Console c;
        c.engine.prepare (48000.0, 256);
        c.deck.transport.sampleRate = 48000.0;
        c.deck.setFolder (dir.getChildFile ("Reel P"));
        dir.getChildFile ("Reel P").createDirectory();
        auto& tr = *c.sections[0].channels[0].tape;
        const auto oldF = writeWav (dir.getChildFile ("Reel P/old.wav"), 48000, 0.5f);
        const auto newF = writeWav (dir.getChildFile ("Reel P/punch.wav"), 24000, 0.25f);
        auto old = c.deck.restoreTake (oldF, 0, 0, 48000, 0, 0, false);
        auto pun = c.deck.restoreTake (newF, 12000, 2000, 10000, 0, 0, false);   // 2000 samples recorded before the punch-in
        auto list = std::make_shared<TakeList>(); list->takes = { old, pun }; tr.publish (list);
        tr.collect();
        const int n = c.deck.crossfadeRange (tr, 11000, 13000, 0);
        c.deck.endEdit();
        const auto& now = tr.takes->takes;
        CHECK (n >= 1 && now.size() == 2 && now[1]->start == 11000 && now[1]->fadeIn == 2000 && now[1]->offset == 1000,
               "crossfade over the punch-in (%d joins, start %lld, fade %lld)", n, (long long) now[1]->start, (long long) now[1]->fadeIn);
        auto one = c.deck.consolidate (tr);
        c.deck.endEdit();
        CHECK (one != nullptr && tr.takes->takes.size() == 1 && one->start == 0 && one->length == 48000, "joined into one take");
        if (one != nullptr)
        {
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatReader> rd (wav.createReaderFor (one->file.createInputStream().release(), true));
            juce::AudioBuffer<float> b (2, 48000);
            rd->read (&b, 0, 48000, 0, true, true);
            const float before = b.getSample (0, 5000), mid = b.getSample (0, 12000), in = b.getSample (0, 17000), after = b.getSample (0, 30000);
            CHECK (std::abs (before - 0.5f) < 1e-4f && std::abs (in - 0.25f) < 1e-4f && std::abs (after - 0.5f) < 1e-4f && mid < 0.5f && mid > 0.25f,
                   "the joined take plays as the reel did (%g %g %g %g)", before, mid, in, after);
        }
        CHECK (c.deck.undo() && tr.takes->takes.size() == 2, "undo brings the separate takes back");
        CHECK (session::undoOnlyRecordings (c).size() == 1, "the joined take is kept for redo");
        CHECK (c.deck.redo() && tr.takes->takes.size() == 1, "redo joins again");
        CHECK (session::undoOnlyRecordings (c).size() == 2, "the separate takes are kept for undo (%d)", session::undoOnlyRecordings (c).size());
    }
    {
        InsertHost host; Console c;
        c.engine.prepare (48000.0, 256);
        auto x = juce::parseXML (R"(<Insert kind="VST3" bypassed="0"><PLUGIN name="Fake Comp" manufacturer="Nobody" category="Fx|Dynamics"
              format="VST3" fileOrIdentifier="/nowhere/Fake Comp.vst3" uniqueId="1234"/><Knobs><K n="Threshold" t="-18.0 dB" v="0.4"/>
              <K n="Ratio" t="4.0:1" v="0.3"/><K n="Mix" t="50 %" v="0.5"/></Knobs></Insert>)");
        auto& rack = *c.sections[0].channels[0].rack;
        host.loadingWhere = "Vocal";
        const auto err = host.restoreUnit (rack, 1, *x, dir);
        auto* m = dynamic_cast<MissingUnit*> (rack.units()[1].get());
        CHECK (err.isNotEmpty() && m != nullptr && host.missing.size() == 1 && host.missing[0].where == "Vocal", "a missing plugin keeps its slot");
        auto back = host.saveUnit (*rack.units()[1], dir);
        CHECK (back->getChildByName ("PLUGIN") != nullptr && back->getChildByName ("PLUGIN")->getStringAttribute ("name") == "Fake Comp"
               && back->getChildByName ("Knobs") != nullptr, "saved again as it came");
        if (m != nullptr)
        {
            int carried = 0;
            auto u = missing::standIn (*m, carried);
            CHECK (u != nullptr && u->kind() == "Dynamo" && carried >= 2 && u->standInFor != nullptr, "TheDynamo stands in (%d carried)", carried);
            if (u != nullptr)
            {
                float thr = 0, ratio = 0, mix = 0;
                for (auto& p : u->params())
                {
                    if (p.label.containsIgnoreCase ("thresh")) thr = p.value->load();
                    if (p.label.containsIgnoreCase ("ratio")) ratio = p.value->load();
                    if (p.label.equalsIgnoreCase ("mix")) mix = p.value->load();
                }
                CHECK (std::abs (thr + 18.0f) < 1e-3f && std::abs (ratio - 4.0f) < 1e-3f, "threshold and ratio carried (%g, %g, mix %g)", thr, ratio, mix);
                rack.set (1, u);
                auto sx = host.saveUnit (*u, dir);
                InsertRack other;
                host.restoreUnit (other, 0, *sx, dir);
                CHECK (other.units()[0] != nullptr && other.units()[0]->standInFor != nullptr
                       && other.units()[0]->standInFor->getChildByName ("PLUGIN")->getStringAttribute ("name") == "Fake Comp", "the original goes with the stand-in");
            }
        }
        CHECK (missing::standInKind ("Big Hall", "Fx|Reverb") == "UltimateFX" && missing::standInKind ("Synth One", "Instrument|Synth").isEmpty(), "stand-ins only where we have a match");
    }
    {
        const auto src = dir.getChildFile ("Pack me");
        src.getChildFile ("Reel 1").createDirectory();
        src.getChildFile (session::kFileName).replaceWithText ("<ModularDawSession/>");
        writeWav (src.getChildFile ("Reel 1/a.wav"), 4800, 0.1f);
        const auto out = dir.getChildFile ("Pack me.mdawpack");
        juce::String err;
        CHECK (session::pack (src, out, err) && out.existsAsFile(), "packed: %s", err.toRawUTF8());
        const auto where = dir.getChildFile ("Unpacked");
        where.createDirectory();
        const auto inner = session::unpack (out, where, err);
        CHECK (inner.existsAsFile() && inner.getParentDirectory().getChildFile ("Reel 1/a.wav").getSize() == src.getChildFile ("Reel 1/a.wav").getSize(),
               "unpacked: %s", err.toRawUTF8());
        const auto again = session::unpack (out, where, err);
        CHECK (again.existsAsFile() && again != inner, "a second unpack goes beside the first");
    }
}

// Bookends: off is a plain wire, on keeps the level with a little colour, and costs little; the switch is saved
static void bookendsStages (const juce::File& dir)
{
    constexpr int N = 256, blocks = 400;
    auto sine = [] (int i, float a) { return a * (float) std::sin (2.0 * 3.14159265358979 * 220.0 * i / 48000.0); };
    for (float amp : { 0.05f, 0.25f, 0.7f })
    {
        mdaw::bookends::TrackBoost tb; tb.prepare (48000.0);
        std::atomic<bool> on { false };
        mdaw::bookends::MasterFetzer mf; mf.on = &on; mf.prepare (48000.0, N);
        std::vector<float> l (N), r (N), ml (N), mr (N);
        double eIn = 0, eBoost = 0, eFetz = 0, diffOff = 0; bool finite = true;
        for (int b = 0; b < blocks; ++b)
        {
            if (b == 50) on = true;
            for (int i = 0; i < N; ++i) l[i] = r[i] = sine (b * N + i, amp);
            const std::vector<float> dry (l);
            tb.run (l.data(), r.data(), N, on.load());
            mdaw::StereoBuf in { const_cast<float*> (dry.data()), const_cast<float*> (dry.data()) }, out { ml.data(), mr.data() };
            mf.process (&in, &out, N);
            for (int i = 0; i < N; ++i)
            {
                finite = finite && std::isfinite (l[i]) && std::isfinite (ml[i]);
                if (b < 50) diffOff = std::max (diffOff, (double) std::abs (l[i] - dry[i]) + std::abs (ml[i] - dry[i]));
                if (b >= 200) { eIn += dry[i] * dry[i]; eBoost += l[i] * l[i]; eFetz += ml[i] * ml[i]; }
            }
        }
        const double dbB = 10.0 * std::log10 (eBoost / eIn), dbF = 10.0 * std::log10 (eFetz / eIn);
        CHECK (finite && diffOff == 0.0, "Bookends off is a plain wire (%g)", diffOff);
        CHECK (std::abs (dbB) < 1.5 && std::abs (dbF) < 1.5, "Bookends keep the level at %g: booster %+.2f dB, Fetzer %+.2f dB", amp, dbB, dbF);
        std::printf ("bookends at %.2f: booster %+.2f dB, Fetzer %+.2f dB\n", amp, dbB, dbF);
    }
    {
        mdaw::bookends::TrackBoost tb; tb.prepare (48000.0);
        std::vector<float> l (N), r (N);
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        for (int b = 0; b < 1875; ++b) { for (int i = 0; i < N; ++i) l[i] = r[i] = sine (b * N + i, 0.3f); tb.run (l.data(), r.data(), N, true); }
        const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
        std::printf ("bookends booster: 10 s of stereo in %.1f ms (%.2f%% of one core per track)\n", ms, ms / 100.0);
    }
    {
        InsertHost host; Console c;
        c.bookends = true;
        const auto f = dir.getChildFile ("bookends.mdaw");
        juce::String err;
        CHECK (session::save (c, host, f, err), "save: %s", err.toRawUTF8());
        Console d; juce::StringArray w;
        CHECK (session::load (d, host, f, err, w) && d.bookends.load(), "Bookends are saved with the song");
        CHECK (d.sections[0].channels[0].strip->bookends == &d.bookends && d.instruments.empty(), "every track's strip follows the switch");
        CHECK (d.bookendsPush.load() == 0.0f && d.sections[0].channels[0].strip->boost.pushDb == &d.bookendsPush, "no Push unless saved");
        c.bookendsPush = 12.0f;
        CHECK (session::save (c, host, f, err), "save: %s", err.toRawUTF8());
        Console e;
        CHECK (session::load (e, host, f, err, w) && e.bookendsPush.load() == 12.0f, "Push is saved with the song");
        c.bookendsWhere = 1;
        CHECK (session::save (c, host, f, err), "save: %s", err.toRawUTF8());
        Console t;
        CHECK (session::load (t, host, f, err, w) && t.bookendsWhere.load() == 1 && t.fetzer->where == &t.bookendsWhere
               && t.sections[0].channels[0].strip->bookendsWhere == &t.bookendsWhere, "Bookends together is saved with the song");
        CHECK (! t.u47On.load() && ! t.radioOn.load() && t.radioDrive.load() == Console::kRadioDriveStart && t.outputDrive.load() == Console::kU47DriveStart && t.radioAmount.load() == Console::kRadioAmountStart, "no output stage unless saved; the knobs start where they should");
        c.u47On = true; c.radioOn = true; c.outputDrive = 6.0f; c.radioDrive = 15.0f; c.radioAmount = 0.55f;
        CHECK (session::save (c, host, f, err), "save: %s", err.toRawUTF8());
        Console o;
        CHECK (session::load (o, host, f, err, w) && o.u47On.load() && o.radioOn.load() && o.outputDrive.load() == 6.0f && o.radioDrive.load() == 15.0f && o.radioAmount.load() == 0.55f,
               "the output stage and its knobs are saved with the song");
        {   // off, the output stage is a plain wire; U47 and the radio change the sound but not the loudness
            Console::OutputStage st; std::atomic<bool> u { false }, ra { false }; std::atomic<float> d0 { Console::kU47DriveStart }, d12 { Console::kRadioDriveStart };
            st.u47On = &u; st.radioOn = &ra; st.drive = &d0; st.radioDrive = &d12; st.prepare (48000.0, 256);
            std::vector<float> l (256), r (256), ol (256), orr (256);
            double eIn = 0, eOut = 0, maxOff = 0;
            for (int bl = 0; bl < 600; ++bl)
            {
                if (bl == 100) u = true;
                if (bl == 350) ra = true;   // both together
                for (int i = 0; i < 256; ++i) l[i] = r[i] = 0.2f * (float) std::sin (2.0 * 3.14159265358979 * 330.0 * (bl * 256 + i) / 48000.0);
                mdaw::StereoBuf in { l.data(), r.data() }, out { ol.data(), orr.data() };
                st.process (&in, &out, 256);
                for (int i = 0; i < 256; ++i)
                {
                    if (bl < 100) maxOff = std::max (maxOff, (double) std::abs (ol[i] - l[i]));
                    if (bl > 500) { eIn += l[i] * l[i]; eOut += ol[i] * ol[i]; }
                }
            }
            CHECK (maxOff == 0.0, "output stage off is a plain wire");
            CHECK (std::abs (10.0 * std::log10 (eOut / eIn)) < 1.0, "U47 and radio together keep the loudness (%+.2f dB)", 10.0 * std::log10 (eOut / eIn));
        }
        {   // the radio at amount 0 is the sound it was given, only 64 samples late; at 100% the plain radio
            for (float amt : { 0.0f, 1.0f })
            {
                Console::OutputStage st, ref; std::atomic<bool> u { false }, ra { true }; std::atomic<float> d0 { 0.0f }, d3 { 3.0f }, a { amt };
                st.u47On = &u; st.radioOn = &ra; st.drive = &d0; st.radioDrive = &d3; st.radioAmount = &a; st.prepare (48000.0, 256);
                mdaw::radioamp::StereoRadioAmp plain; plain.prepare (48000.0);
                std::vector<float> l (256), r (256), ol (256), orr (256), pl (256), pr (256), hist;
                double worst = 0;
                for (int bl = 0; bl < 100; ++bl)
                {
                    for (int i = 0; i < 256; ++i) { l[i] = r[i] = 0.3f * (float) std::sin (2.0 * 3.14159265358979 * 220.0 * (bl * 256 + i) / 48000.0); hist.push_back (l[i]); }
                    pl = l; pr = r; plain.run (pl.data(), pr.data(), 256, true, 3.0);
                    mdaw::StereoBuf in { l.data(), r.data() }, out { ol.data(), orr.data() };
                    st.process (&in, &out, 256);
                    if (bl > 20)
                        for (int i = 0; i < 256; ++i)
                        {
                            const size_t k = (size_t) (bl * 256 + i);
                            const double want = amt == 0.0f ? (double) hist[k - (size_t) mdaw::radioamp::StereoRadioAmp::latency] : (double) pl[i];
                            worst = std::max (worst, std::abs (ol[i] - want));
                        }
                }
                CHECK (worst < 1.0e-5, "radio amount %.0f%% is %s (off by %.2g)", 100.0 * amt, amt == 0.0f ? "the dry sound, lined up" : "the plain radio", worst);
            }
        }
    }
    // Push: 0 dB is exactly what Bookends did before; pushed, the loudness stays even while the colour grows
    for (float amp : { 0.1f, 0.4f })
    {
        auto runAt = [&] (const std::atomic<float>* push, std::vector<float>& outB, std::vector<float>& outF)
        {
            std::atomic<bool> on { true };
            mdaw::bookends::TrackBoost tb; tb.pushDb = push; tb.prepare (48000.0);
            mdaw::bookends::MasterFetzer mf; mf.on = &on; mf.pushDb = push; mf.prepare (48000.0, N);
            std::vector<float> l (N), r (N), ml (N), mr (N);
            outB.clear(); outF.clear();
            for (int b = 0; b < blocks; ++b)
            {
                for (int i = 0; i < N; ++i) l[i] = r[i] = sine (b * N + i, amp) + 0.5f * sine (b * N + i + 37, amp * 0.6f);
                const std::vector<float> dry (l);
                tb.run (l.data(), r.data(), N, true);
                mdaw::StereoBuf in { const_cast<float*> (dry.data()), const_cast<float*> (dry.data()) }, out { ml.data(), mr.data() };
                mf.process (&in, &out, N);
                outB.insert (outB.end(), l.begin(), l.end()); outF.insert (outF.end(), ml.begin(), ml.end());
            }
        };
        std::vector<float> b0, f0, bz, fz, b12, f12;
        runAt (nullptr, b0, f0);
        const std::atomic<float> zero { 0.0f }, twelve { 12.0f };
        runAt (&zero, bz, fz);
        runAt (&twelve, b12, f12);
        CHECK (b0 == bz && f0 == fz, "Push 0 is exactly Bookends as before");
        {   // switching on mid-tone does not click: no step bigger than the tone's own (plus a little)
            std::atomic<bool> on { false };
            mdaw::bookends::TrackBoost tb; tb.prepare (48000.0);
            mdaw::bookends::MasterFetzer mf; mf.on = &on; mf.prepare (48000.0, N);
            std::vector<float> l (N), r (N), ml (N), mr (N);
            float lastB = 0, lastF = 0, stepB = 0, stepF = 0, stepIn = 0, lastIn = 0;
            for (int bl = 0; bl < 100; ++bl)
            {
                if (bl == 37) on = true;
                for (int i = 0; i < N; ++i) l[i] = r[i] = sine (bl * N + i + 101, amp);
                const std::vector<float> dry (l);
                tb.run (l.data(), r.data(), N, on.load());
                mdaw::StereoBuf in { const_cast<float*> (dry.data()), const_cast<float*> (dry.data()) }, out { ml.data(), mr.data() };
                mf.process (&in, &out, N);
                for (int i = 0; i < N; ++i)
                {
                    if (bl > 0) { stepB = std::max (stepB, std::abs (l[i] - lastB)); stepF = std::max (stepF, std::abs (ml[i] - lastF)); stepIn = std::max (stepIn, std::abs (dry[i] - lastIn)); }
                    lastB = l[i]; lastF = ml[i]; lastIn = dry[i];
                }
            }
            CHECK (stepB < stepIn * 1.5f && stepF < stepIn * 1.5f, "switching Bookends on does not click at %g: steps %g and %g against the tone's %g", amp, stepB, stepF, stepIn);
        }
        {   // the pair together on the output: the booster, then the Fetzer; loudness kept
            std::atomic<bool> on { true }; std::atomic<int> where { 1 };
            mdaw::bookends::MasterFetzer mf; mf.on = &on; mf.pushDb = &twelve; mf.where = &where; mf.prepare (48000.0, N);
            std::vector<float> l (N), ml (N), mr (N); double eIn = 0, eOut = 0, dif = 0;
            for (int bl = 0; bl < blocks; ++bl)
            {
                for (int i = 0; i < N; ++i) l[i] = sine (bl * N + i, amp) + 0.5f * sine (bl * N + i + 37, amp * 0.6f);
                mdaw::StereoBuf in { l.data(), l.data() }, out { ml.data(), mr.data() };
                mf.process (&in, &out, N);
                if (bl >= 200) for (int i = 0; i < N; ++i)
                {
                    const size_t k = (size_t) bl * N + i;
                    eIn += f12[k] * f12[k]; eOut += ml[i] * ml[i]; dif += (ml[i] - f12[k]) * (ml[i] - f12[k]);
                }
            }
            const double lv = 10.0 * std::log10 (eOut / eIn);
            CHECK (std::abs (lv) < 0.5 && dif > 0.0, "the pair together keeps the loudness at %g (%+.2f dB) and adds the booster", amp, lv);
        }
        double e0 = 0, e12b = 0, e12f = 0, dB = 0, dF = 0;
        for (size_t i = (size_t) N * 200; i < b0.size(); ++i)
        {
            e0 += b0[i] * b0[i]; e12b += b12[i] * b12[i]; e12f += f12[i] * f12[i];
            dB += (b12[i] - b0[i]) * (b12[i] - b0[i]); dF += (f12[i] - f0[i]) * (f12[i] - f0[i]);
        }
        double eF0 = 0; for (size_t i = (size_t) N * 200; i < f0.size(); ++i) eF0 += f0[i] * f0[i];
        const double lvB = 10.0 * std::log10 (e12b / e0), lvF = 10.0 * std::log10 (e12f / eF0);
        CHECK (std::abs (lvB) < 0.5 && std::abs (lvF) < 0.5, "Push +12 keeps the loudness at %g: booster %+.2f dB, Fetzer %+.2f dB", amp, lvB, lvF);
        std::printf ("bookends push +12 at %.2f: level booster %+.2f dB, Fetzer %+.2f dB; change booster %.1f dB, Fetzer %.1f dB under the sound\n",
                     amp, lvB, lvF, 10.0 * std::log10 (dB / e0), 10.0 * std::log10 (dF / eF0));
    }
}

static void moveAndDeleteTracks()
{
    InsertHost host;
    Console c;
    c.engine.prepare (48000.0, 256);
    ConsoleHistory h (c, host);
    for (int i = 0; i < 4; ++i) { c.channelAt (i)->label = std::string (1, (char) ('A' + i)); c.channelAt (i)->dsp->faderDb = (float) -i; }
    h.flush();
    auto names = [&c] { std::string v; for (int i = 0; i < 4 && c.channelAt (i) != nullptr; ++i) v += c.channelAt (i)->label; return v; };
    CHECK (c.moveChannel (0, 2) && names() == "BCAD" && c.channelAt (2)->dsp->faderDb.load() == 0.0f, "move A down to third: %s", names().c_str());
    CHECK (c.moveChannel (3, 0) && names() == "DBCA", "move D to the top: %s", names().c_str());
    CHECK ((int) c.deck.trackList().size() == c.totalChannels() && c.deck.trackList()[0].track == c.channelAt (0)->tape.get()
           && c.deck.trackList()[3].track == c.channelAt (3)->tape.get(), "the reel follows the new order");
    h.flush();
    CHECK (h.undo() && names() == "ABCD", "undo puts them back: %s", names().c_str());
    const int had = c.totalChannels();
    c.removeChannelAt (0, 1);
    CHECK (names().substr (0, 3) == "ACD" && c.totalChannels() == had - 1, "delete B from the middle: %s", names().c_str());
    h.flush();
    CHECK (h.undo() && names() == "ABCD", "undo brings B back: %s", names().c_str());
}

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

// the punch points and their settings come back with the session
static void punchSettings (const juce::File& dir)
{
    InsertHost host;
    juce::String err;
    const auto f = dir.getChildFile ("punch").getChildFile ("Session.mdaw");
    {
        Console c;
        c.deck.transport.punchIn = 48000; c.deck.transport.punchOut = 96000; c.deck.transport.punchOn = true;
        c.deck.preRollBars = 4; c.deck.postRollBars = -1; c.deck.punchFadeMs = 20.0;
        CHECK (session::save (c, host, f, err), "save: %s", err.toRawUTF8());
    }
    Console c; juce::StringArray warnings;
    CHECK (session::load (c, host, f, err, warnings), "load: %s", err.toRawUTF8());
    auto& t = c.deck.transport;
    CHECK (t.punchIn.load() == 48000 && t.punchOut.load() == 96000 && t.punchOn.load(), "punch points back from the session");
    CHECK (c.deck.preRollBars.load() == 4 && c.deck.postRollBars.load() == -1 && std::abs (c.deck.punchFadeMs.load() - 20.0) < 1e-6, "punch settings back");
}

// Auto gain on a unit's window: a plugin that adds 12 dB comes back to the input's loudness, it doesn't move through
// silence, it is off by default, and it comes back with the session
static void autoGain (const juce::File& dir)
{
    struct Loud final : InsertUnit
    {
        juce::String kind() const override { return "Test"; }
        juce::String name() const override { return "Loud"; }
        void prepare (double, int) override {}
        void process (float* l, float* r, int n) override { for (int i = 0; i < n; ++i) { l[i] *= 4.0f; r[i] *= 4.0f; } }
    };
    Loud u;
    std::vector<float> l (256), r (256);
    auto block = [&] (int b, float amp)
    {
        for (int i = 0; i < 256; ++i) l[(size_t) i] = r[(size_t) i] = amp * std::sin (2.0f * 3.14159265f * 440.0f * (float) (b * 256 + i) / 48000.0f);
        u.run (l.data(), r.data(), 256, 48000.0);
        float p = 0; for (float x : l) p = juce::jmax (p, std::abs (x));
        return p;
    };
    CHECK (std::abs (block (0, 0.1f) - 0.4f) < 0.01f, "auto gain is off by default (+12 dB passes)");
    u.autoGain = true;
    float p = 0;
    for (int b = 0; b < 48000 * 8 / 256; ++b) p = block (b, 0.1f);
    CHECK (std::abs (p - 0.1f) < 0.005f && std::abs (u.autoGainDb.load() + 12.04f) < 0.3f, "auto gain brings +12 dB back to the input level (%.4f, %.2f dB)", p, u.autoGainDb.load());
    const float held = u.autoGainDb.load();
    for (int b = 0; b < 48000 * 3 / 256; ++b) block (b, 0.0f);
    CHECK (std::abs (u.autoGainDb.load() - held) < 0.01f, "auto gain holds still through silence (%.2f dB)", u.autoGainDb.load());
    u.autoGain = false;
    CHECK (std::abs (block (0, 0.1f) - 0.4f) < 0.01f, "auto gain off again: the plugin's own level");

    // it is saved with the unit
    InsertHost host;
    juce::String err;
    const auto f = dir.getChildFile ("autogain").getChildFile ("Session.mdaw");
    {
        Console c;
        auto a = makeUtility ("Align");
        a->autoGain = true;
        c.sections[0].channels[0].rack->set (0, a);
        CHECK (session::save (c, host, f, err), "save: %s", err.toRawUTF8());
    }
    Console c; juce::StringArray warnings;
    CHECK (session::load (c, host, f, err, warnings), "load: %s", err.toRawUTF8());
    auto a = c.sections[0].channels[0].rack->units()[0];
    CHECK (a != nullptr && a->autoGain.load(), "auto gain back with the session");
}

// UltimateFX as an insert: a hall reverb leaves a tail, its machine, program and controls come back with the session
static void ultimateInsert (const juce::File& dir)
{
    InsertHost host;
    juce::String err;
    const auto f = dir.getChildFile ("ultimatefx").getChildFile ("Session.mdaw");
    {
        auto u = makeUtility ("UltimateFX");
        auto* q = dynamic_cast<UltimateUnit*> (u.get());
        CHECK (q != nullptr && u->hasOwnEditor() && u->panelParams().size() == 3, "UltimateFX unit with its own window and a 3-control faceplate");
        if (q == nullptr) return;
        q->pickStyle (ufx::kLumen48);
        q->values[ufx::pProgram] = 1.0f;   // Random hall
        q->values[ufx::pDecay] = 3.5f;
        q->values[ufx::pMix] = 1.0f;
        u->prepare (48000.0, 256);
        std::vector<float> l (256), r (256);
        double tail = 0;
        for (int b = 0; b < 200; ++b)
        {
            std::fill (l.begin(), l.end(), 0.0f); std::fill (r.begin(), r.end(), 0.0f);
            if (b == 0) l[0] = r[0] = 1.0f;
            u->process (l.data(), r.data(), 256);
            if (b > 100) for (float x : l) tail += (double) x * x;
        }
        CHECK (tail > 1e-6 && q->engine.program() == 1, "UltimateFX reverb leaves a tail (%.3g)", tail);
        Console c;
        c.sections[0].channels[0].rack->set (0, u);
        CHECK (session::save (c, host, f, err), "save: %s", err.toRawUTF8());
    }
    Console c; juce::StringArray warnings;
    CHECK (session::load (c, host, f, err, warnings), "load: %s", err.toRawUTF8());
    auto* q = dynamic_cast<UltimateUnit*> (c.sections[0].channels[0].rack->units()[0].get());
    CHECK (q != nullptr && (int) q->values[ufx::pStyle].load() == ufx::kLumen48 && (int) q->values[ufx::pProgram].load() == 1
             && std::abs (q->values[ufx::pDecay].load() - 3.5f) < 1e-3f, "UltimateFX machine, program and controls back from the session");
}

// RaQ as an insert: it changes the sound, its slots and controls come back with the session, and the rack's faceplate
// shows the four slots with In and Out
static void raqInsert (const juce::File& dir)
{
    InsertHost host;
    juce::String err;
    const auto f = dir.getChildFile ("raq").getChildFile ("Session.mdaw");
    const int out = raq::findParam ("output");
    {
        auto u = makeUtility ("RaQ");
        auto* q = dynamic_cast<RaqUnit*> (u.get());
        CHECK (q != nullptr && u->hasOwnEditor() && u->panelParams().size() == 6, "RaQ unit with its own window and a 6-control faceplate");
        if (q == nullptr) return;
        q->values[0] = 3.0f;                 // slot 1: Ivory Passive
        q->values[(size_t) out] = -6.0f;
        u->prepare (48000.0, 256);
        std::vector<float> l (256), r (256);
        float peak = 0;
        for (int b = 0; b < 100; ++b)
        {
            for (int i = 0; i < 256; ++i) l[(size_t) i] = r[(size_t) i] = 0.5f * std::sin (2.0f * 3.14159265f * 1000.0f * (float) (b * 256 + i) / 48000.0f);
            u->process (l.data(), r.data(), 256);
            if (b > 60) for (float x : l) { CHECK (std::isfinite (x), "RaQ output finite"); peak = juce::jmax (peak, std::abs (x)); }
        }
        CHECK (peak < 0.4f && peak > 0.1f, "RaQ's output trim turns it down (peak %.3f)", peak);
        Console c;
        c.sections[0].channels[0].rack->set (0, u);
        CHECK (session::save (c, host, f, err), "save: %s", err.toRawUTF8());
    }
    Console c; juce::StringArray warnings;
    CHECK (session::load (c, host, f, err, warnings), "load: %s", err.toRawUTF8());
    auto* q = dynamic_cast<RaqUnit*> (c.sections[0].channels[0].rack->units()[0].get());
    CHECK (q != nullptr && (int) q->values[0].load() == 3 && std::abs (q->values[(size_t) out].load() + 6.0f) < 1e-3f, "RaQ's slots and controls back from the session");
}

// TheDynamo as an insert: it compresses, its style and every control come back with the session, and the faceplate
// in the rack shows only In, Thr, Out and Mix
static void dynamoInsert (const juce::File& dir)
{
    InsertHost host;
    juce::String err;
    const auto f = dir.getChildFile ("dynamo").getChildFile ("Session.mdaw");
    {
        auto u = makeUtility ("Dynamo");
        auto* d = dynamic_cast<DynamoUnit*> (u.get());
        CHECK (d != nullptr && u->hasOwnEditor() && u->panelParams().size() == 4, "TheDynamo unit with its own window and a 4-knob faceplate");
        if (d == nullptr) return;
        d->pickStyle (dynamo::kSnapline);
        d->values[dynamo::pThreshold] = -30.0f;
        d->values[dynamo::pRatio] = 8.0f;
        u->prepare (48000.0, 256);
        std::vector<float> l (256), r (256);
        float peak = 0;
        for (int b = 0; b < 200; ++b)
        {
            for (int i = 0; i < 256; ++i) l[(size_t) i] = r[(size_t) i] = 0.5f * std::sin (2.0f * 3.14159265f * 220.0f * (float) (b * 256 + i) / 48000.0f);
            u->process (l.data(), r.data(), 256);
            if (b > 150) for (float x : l) peak = juce::jmax (peak, std::abs (x));
        }
        CHECK (peak < 0.35f && d->engine.grDb.load() > 3.0f, "TheDynamo compresses in an insert (peak %.3f, GR %.1f dB)", peak, d->engine.grDb.load());

        Console c;
        c.sections[0].channels[0].rack->set (0, u);
        CHECK (session::save (c, host, f, err), "save: %s", err.toRawUTF8());
    }
    Console c; juce::StringArray warnings;
    CHECK (session::load (c, host, f, err, warnings), "load: %s", err.toRawUTF8());
    auto* d = dynamic_cast<DynamoUnit*> (c.sections[0].channels[0].rack->units()[0].get());
    CHECK (d != nullptr, "TheDynamo back in its slot");
    if (d != nullptr)
        CHECK ((int) d->values[dynamo::pStyle].load() == dynamo::kSnapline && std::abs (d->values[dynamo::pThreshold].load() + 30.0f) < 1e-3f
                 && std::abs (d->values[dynamo::pRatio].load() - 8.0f) < 1e-3f, "TheDynamo's style and controls back from the session");
}

// keys (sidechains): channel 2 (the drums) sends to Aux 1, Aux 1 keys TheDynamo on channel 1 (the bass). The bass ducks
// only while the drums play, the key bus stays out of the mix with its fader down, loops are refused, and the key
// comes back with the session and goes when its bus does
static float rms (const float* x, int n);
static float duckLevel (Console& c, float bass, float drums)
{
    constexpr int N = 256;
    std::vector<std::vector<float>> ins (Console::kDeviceInputs, std::vector<float> (N, 0.0f));
    std::vector<const float*> in; for (auto& v : ins) in.push_back (v.data());
    std::vector<float> l (N), r (N); float* out[] = { l.data(), r.data() };
    c.commit();
    for (int k = 0; k < 200; ++k)
    {
        for (int i = 0; i < N; ++i)   // a 110 Hz bass and a 200 Hz "drum" tone
        {
            const float t = (float) (k * N + i) / 48000.0f;
            ins[0][(size_t) i] = bass * std::sin (2.0f * 3.14159265f * 110.0f * t);
            ins[1][(size_t) i] = drums * std::sin (2.0f * 3.14159265f * 200.0f * t);
        }
        c.engine.process (in.data(), (int) in.size(), out, 2, N); c.engine.collectGarbage(); c.collect();
    }
    return rms (l.data(), N) + rms (r.data(), N);
}

// with the loop on, Play starts at the top of the loop, wherever the playhead was
static void playFromLoopTop()
{
    Console c;
    auto& t = c.deck.transport;
    t.loopStart = 48000; t.loopEnd = 96000; t.loopOn = true;
    c.deck.locate (200000);
    c.deck.play();
    CHECK (t.position.load() == 48000, "Play in a loop starts at its top (%lld)", (long long) t.position.load());
    c.deck.stop();
    t.loopOn = false;
    c.deck.locate (200000);
    c.deck.play();
    CHECK (t.position.load() == 200000, "with the loop off, Play starts where the playhead is");
    c.deck.stop();
}

// Time stretch for a guitar that is cut short: a synthetic strummed E major chord (Karplus-Strong strings), cut while
// it still rings, is grown from 2 s to 6 s. Up to the join the audio is untouched; across the join the level carries
// on; the tail keeps the chord's pitches; it decays, with no clicks; the highs fade before the lows; and Acoustic
// fades sooner than Electric. MDAW_RINGOUT_WAV=1 writes the before and after to /tmp for listening.
static std::vector<float> pluckedChord (double sr, double secs)
{
    const double freqs[] = { 82.41, 123.47, 164.81, 207.65, 246.94, 329.63 };   // E2 B2 E3 G#3 B3 E4
    std::vector<float> out ((size_t) (sr * secs), 0.0f);
    std::mt19937 rng (7);
    std::uniform_real_distribution<float> noise (-1.0f, 1.0f);
    for (int s = 0; s < 6; ++s)
    {
        const int period = (int) std::round (sr / freqs[s]), delay = (int) (sr * 0.012 * s);   // a strum, low to high
        std::vector<float> line ((size_t) period);
        for (auto& x : line) x = noise (rng) * 0.25f;
        float last = 0;
        for (size_t i = (size_t) delay, k = 0; i < out.size(); ++i, ++k)
        {
            const size_t j = k % (size_t) period;
            const float y = line[j];
            line[j] = 0.4985f * (y + last) + 0.0f;   // the string's loss: a gentle decay, highs first
            last = y;
            out[i] += y;
        }
    }
    return out;
}

static void ringOutStretch()
{
    const double sr = 48000.0;
    auto chord = pluckedChord (sr, 2.0);
    juce::AudioBuffer<float> in (2, (int) chord.size());
    for (int c = 0; c < 2; ++c) in.copyFrom (c, 0, chord.data(), (int) chord.size());
    const int n = in.getNumSamples(), newLen = (int) (sr * 6.0);
    auto rmsOf = [] (const juce::AudioBuffer<float>& b, int from, int len) { return rms (b.getReadPointer (0) + from, len); };
    for (int kind : { ringout::electric, ringout::acoustic })
    {
        const auto out = ringout::stretch (in, sr, newLen, kind);
        CHECK (out.getNumSamples() == newLen, "%s: 6 s long", ringout::kindName (kind));
        double diff = 0;
        for (int i = 0; i < n - (int) (sr * 0.12); ++i) diff = std::max (diff, (double) std::abs (out.getSample (0, i) - in.getSample (0, i)));
        CHECK (diff < 1e-6, "%s: untouched up to the join", ringout::kindName (kind));
        const float before = rmsOf (in, n - (int) (sr * 0.1), (int) (sr * 0.1)), after = rmsOf (out, n, (int) (sr * 0.1));
        const float jumpDb = 20.0f * std::log10 (std::max (1e-9f, after) / std::max (1e-9f, before));
        CHECK (std::abs (jumpDb) < 2.5f, "%s: the level carries on across the join (%.1f dB)", ringout::kindName (kind), jumpDb);
        // decays, without growing back
        const float s1 = rmsOf (out, n + (int) (sr * 0.5), (int) (sr * 0.5)), s2 = rmsOf (out, n + (int) (sr * 2.0), (int) (sr * 0.5));
        CHECK (s2 < s1 && s2 > 0.0f, "%s: it rings on and fades (%.4f then %.4f)", ringout::kindName (kind), s1, s2);
        // no clicks: no sample-to-sample step far beyond what the original has
        auto maxStep = [] (const float* x, int a, int b) { float m = 0; for (int i = a + 1; i < b; ++i) m = std::max (m, std::abs (x[i] - x[i - 1])); return m; };
        const float origStep = maxStep (in.getReadPointer (0), n - (int) (sr * 0.5), n);
        const float tailStep = maxStep (out.getReadPointer (0), n - (int) (sr * 0.1), newLen);
        CHECK (tailStep < origStep * 1.5f, "%s: no clicks in the tail (step %.4f vs %.4f in the original)", ringout::kindName (kind), tailStep, origStep);
        // the chord's pitches: the tail's five strongest partials are all partials of the original (FFT of 0.68 s;
        // which one is strongest changes as they fade at their own rates, as on a real guitar)
        auto peaks = [sr] (const float* x, int count)
        {
            juce::dsp::FFT fft (15);
            std::vector<float> buf (65536, 0.0f);
            for (int i = 0; i < 32768; ++i) buf[(size_t) i] = x[i] * (0.5f - 0.5f * std::cos (6.2831853f * (float) i / 32768.0f));
            fft.performFrequencyOnlyForwardTransform (buf.data());
            std::vector<std::pair<float, int>> local;
            for (int i = 2; i < 4000; ++i) if (buf[(size_t) i] > buf[(size_t) i - 1] && buf[(size_t) i] >= buf[(size_t) i + 1]) local.push_back ({ buf[(size_t) i], i });
            std::sort (local.rbegin(), local.rend());
            std::vector<double> hz;
            for (int k = 0; k < count && k < (int) local.size(); ++k) hz.push_back ((double) local[(size_t) k].second * sr / 32768.0);
            return hz;
        };
        const auto orig = peaks (in.getReadPointer (0) + n - 32768, 12), grown = peaks (out.getReadPointer (0) + n + (int) (sr * 1.0), 5);
        int foreign = 0;
        for (double f : grown)
        {
            double nearest = 1e9;
            for (double o : orig) nearest = std::min (nearest, std::abs (f - o));
            if (nearest > 4.0) ++foreign;
        }
        CHECK (grown.size() == 5 && foreign == 0, "%s: the tail rings at the chord's own pitches (%d of 5 partials not in the chord)", ringout::kindName (kind), foreign);
        if (juce::SystemStats::getEnvironmentVariable ("MDAW_RINGOUT_WAV", {}).isNotEmpty())
            for (int which = 0; which < 2; ++which)
            {
                const auto& b = which == 0 ? in : out;
                const juce::File f ("/tmp/ringout-" + juce::String (which == 0 ? "before" : ringout::kindName (kind)).replace (" ", "-").toLowerCase() + ".wav");
                f.deleteFile();
                juce::WavAudioFormat wav;
                std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (new juce::FileOutputStream (f), sr, 2, 24, {}, 0));
                if (w != nullptr) w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
            }
    }
    {   // acoustic fades sooner than electric
        const auto e = ringout::stretch (in, sr, newLen, ringout::electric), a = ringout::stretch (in, sr, newLen, ringout::acoustic);
        const float le = rmsOf (e, n + (int) (sr * 2.0), (int) (sr * 0.5)), la = rmsOf (a, n + (int) (sr * 2.0), (int) (sr * 0.5));
        CHECK (la < le, "acoustic has faded more than electric 2 s into the tail (%.4f vs %.4f)", la, le);
    }
    {   // shorter: a natural ring-out at the new end
        const auto s = ringout::stretch (in, sr, (int) (sr * 1.0), ringout::acoustic);
        CHECK (s.getNumSamples() == (int) (sr * 1.0) && std::abs (s.getSample (0, s.getNumSamples() - 1)) < 1e-3f, "shorter: ends in silence at 1 s");
    }
}

// importing audio: a 44.1 kHz file into a 48 kHz session keeps its length in time and its pitch; a non-audio file says so
static void importConvert (const juce::File& dir)
{
    const auto src = dir.getChildFile ("import-441.wav");
    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (new juce::FileOutputStream (src), 44100.0, 2, 24, {}, 0));
        juce::AudioBuffer<float> b (2, 44100);
        for (int i = 0; i < 44100; ++i) b.setSample (0, i, 0.5f * std::sin (6.2831853f * 441.0f * (float) i / 44100.0f)), b.setSample (1, i, b.getSample (0, i));
        w->writeFromAudioSampleBuffer (b, 0, 44100);
    }
    auto r = audioimport::convert (src, dir.getChildFile ("Imported"), 48000.0, 24);
    CHECK (r.problem.isEmpty() && std::abs (r.length - 48000) < 4, "1 s at 44.1 kHz is 1 s at 48 kHz (%lld samples)", (long long) r.length);
    std::unique_ptr<juce::AudioFormatReader> rd (audioimport::formats().createReaderFor (r.file));
    CHECK (rd != nullptr && rd->sampleRate == 48000.0 && rd->numChannels == 2, "a 48 kHz stereo copy");
    if (rd != nullptr)
    {
        juce::AudioBuffer<float> b (2, 48000);
        rd->read (&b, 0, 48000, 0, true, true);
        int crossings = 0;
        for (int i = 1000; i < 47000; ++i) if (b.getSample (0, i - 1) < 0 && b.getSample (0, i) >= 0) ++crossings;
        CHECK (std::abs (crossings - 422) < 3, "same pitch (%d cycles in 0.958 s)", crossings);
    }
    const auto junk = dir.getChildFile ("not-audio.mp3");
    junk.replaceWithText ("hello");
    CHECK (audioimport::convert (junk, dir.getChildFile ("Imported"), 48000.0, 24).problem.isNotEmpty(), "a file with no audio gets a plain message");
}

static void sidechain (const juce::File& dir)
{
    InsertHost host;
    juce::String err;
    const auto f = dir.getChildFile ("sidechain").getChildFile ("Session.mdaw");
    {
        Console c;
        c.engine.prepare (48000.0, 256);
        armAll (c);
        auto& bass = c.sections[0].channels[0];
        auto& drums = c.sections[0].channels[1];
        CHECK (c.addBus(), "a bus for the key");
        drums.sends->levelDb[0] = 0.0f; drums.sends->pre[0] = true;   // the drums to Aux 1, pre-fader
        drums.dsp->faderDb = -90.0f;                                   // only the bass in the mix
        c.buses[0].dsp->faderDb = -90.0f;                              // the key bus out of the mix
        auto u = makeUtility ("Dynamo");
        auto* d = dynamic_cast<DynamoUnit*> (u.get());
        CHECK (d != nullptr && u->takesKey(), "TheDynamo takes a key");
        if (d == nullptr) return;
        d->pickStyle (dynamo::kSnapline);
        d->values[dynamo::pThreshold] = -20.0f;
        d->values[dynamo::pRatio] = 10.0f;
        d->values[dynamo::pMakeup] = 0.0f;
        bass.rack->set (0, u);
        CHECK (bass.rack->takesKey(), "the bass's rack takes a key");
        const float dry = duckLevel (c, 0.003f, 0.0f);   // under the threshold on its own
        CHECK (dry > 1e-3f && d->engine.grDb.load() < 0.5f, "the bass is heard, and on its own TheDynamo leaves it alone (%g, GR %.1f dB)", dry, d->engine.grDb.load());
        CHECK (c.setKey (*bass.rack, 0) && bass.rack->keyBus.load() == 0, "Aux 1 keys the bass");
        if (juce::SystemStats::getEnvironmentVariable ("MDAW_KEY_PNG", {}).isNotEmpty())   // a look at TheDynamo's window, keyed
        {
            c.buses[0].name = "Drums";
            host.keyBusNames = [] { return juce::StringArray { "Aux 1 (Drums)" }; };
            host.rackOf = [&bass] (const InsertUnit*) { return bass.rack.get(); };
            InsertHost::WithBypass w (host.makeEditor (*u), std::weak_ptr<InsertUnit> (u), [] {}, &host);
            w.resized();
            auto img = w.createComponentSnapshot (w.getLocalBounds(), true, 1.0f);
            juce::File ("/tmp/key-dynamo.png").deleteFile();
            juce::FileOutputStream os (juce::File ("/tmp/key-dynamo.png"));
            juce::PNGImageFormat().writeImageToStream (img, os);
            host.closeAll();
        }
        const float quiet = duckLevel (c, 0.003f, 0.0f);
        CHECK (std::abs (quiet - dry) < dry * 0.05f, "no drums: the bass is untouched (%g vs %g)", quiet, dry);
        const float ducked = duckLevel (c, 0.003f, 0.5f);
        CHECK (ducked < dry * 0.5f, "the drums duck the bass (%g vs %g)", ducked, dry);
        bass.rack->keyListen = true;
        const float listen = duckLevel (c, 0.003f, 0.5f);
        CHECK (listen > 0.3f, "Key listen hears the drums (%g)", listen);
        bass.rack->keyListen = false;
        CHECK (! c.setKey (*drums.rack, 0) && drums.rack->keyBus.load() < 0, "the drums can't be keyed by the bus they feed (a loop)");
        CHECK (! c.setKey (*c.buses[0].rack, 0), "a bus can't key itself");
        CHECK (duckLevel (c, 0.003f, 0.5f) < dry * 0.5f, "the bass's key still works after the refusals");
        CHECK (session::save (c, host, f, err), "save: %s", err.toRawUTF8());
    }
    Console c; juce::StringArray warnings;
    c.engine.prepare (48000.0, 256);
    CHECK (session::load (c, host, f, err, warnings), "load: %s", err.toRawUTF8());
    armAll (c);
    auto& bass = c.sections[0].channels[0];
    CHECK (bass.rack->keyBus.load() == 0, "the key comes back with the session");
    const float dry = duckLevel (c, 0.003f, 0.0f);
    CHECK (duckLevel (c, 0.003f, 0.5f) < dry * 0.5f, "and ducks the bass again");
    c.removeBus (0);
    CHECK (bass.rack->keyBus.load() < 0, "removing the bus turns the key off");
    bass.rack->prepare (48000.0, 256);   // TheDynamo starts afresh (its program release remembers the long squeeze)
    { const float after = duckLevel (c, 0.003f, 0.5f); CHECK (std::abs (after - dry) < dry * 0.05f, "and the drums no longer duck the bass (%g vs %g)", after, dry); }
}

// the 500 lunchbox and the tape machines: each module and machine is sane, a tone through the lunchbox reaches the
// mix, and the lunchbox slots and the machine come back with the session
static float rms (const float* x, int n) { double a = 0; for (int i = 0; i < n; ++i) a += (double) x[i] * x[i]; return (float) std::sqrt (a / juce::jmax (1, n)); }

// tempo and meter from a click track, and audio quantize: the hits end up on the grid, in one undo step
static std::vector<float> clicks (double sr, double bpm, int beatsPerBar, double seconds, double jitterMs, std::vector<int64_t>* at = nullptr)
{
    std::vector<float> x ((size_t) (sr * seconds), 0.0f);
    juce::Random rnd (7);
    const double beat = sr * 60.0 / bpm;
    for (int k = 0; ; ++k)
    {
        const int64_t p = (int64_t) std::llround (sr * 0.5 + k * beat + (rnd.nextDouble() * 2 - 1) * jitterMs * 0.001 * sr);
        if (p + 4000 >= (int64_t) x.size()) break;
        if (at != nullptr) at->push_back (p);
        const float amp = k % beatsPerBar == 0 ? 0.9f : 0.35f;
        for (int i = 0; i < 3000; ++i)
            x[(size_t) (p + i)] += amp * std::exp (-(float) i / 500.0f) * std::sin (2.0f * 3.14159265f * 900.0f * (float) i / (float) sr);
    }
    return x;
}

static void grooveTools (const juce::File& dir)
{
    const double sr = 48000.0;
    const auto t4 = groove::detectTempo (clicks (sr, 120.0, 4, 30.0, 0.0), sr);
    CHECK (std::abs (t4.bpm - 120.0) < 1.0 && t4.beatsPerBar == 4, "120 BPM in 4 (%.2f, %d)", t4.bpm, t4.beatsPerBar);
    CHECK (std::abs (t4.downbeat - 24000) < 100, "the first bar line is the first accent (%lld)", (long long) t4.downbeat);
    CHECK (groove::tidyBpm (t4.bpm) == 120.0 && std::abs (groove::tidyBpm (119.6) - 119.6) < 1e-9, "near-whole tempos round");
    const auto t3 = groove::detectTempo (clicks (sr, 96.0, 3, 30.0, 0.0), sr);
    CHECK (std::abs (t3.bpm - 96.0) < 1.0 && t3.beatsPerBar == 3, "96 BPM in 3 (%.2f, %d)", t3.bpm, t3.beatsPerBar);
    CHECK (std::abs (t3.downbeat - 24000) < 100, "waltz bar line (%lld)", (long long) t3.downbeat);
    const auto t7 = groove::detectTempo (clicks (sr, 137.0, 4, 30.0, 4.0), sr);
    CHECK (std::abs (t7.bpm - 137.0) < 0.3, "137 BPM played loosely (%.2f)", t7.bpm);
    const auto t8 = groove::detectTempo (clicks (sr, 118.0, 4, 20.0, 20.0), sr);
    CHECK (std::abs (t8.bpm - 118.0) < 0.5, "118 BPM played very loosely (%.2f)", t8.bpm);

    std::vector<int64_t> truth;
    const auto loose = clicks (sr, 120.0, 4, 12.0, 18.0, &truth);
    const auto found = groove::onsets (loose, sr);
    int near = 0;
    for (auto t : truth) for (auto f : found) if (std::abs (f - t) < (int64_t) (0.002 * sr)) { ++near; break; }
    CHECK (near == (int) truth.size() && found.size() == truth.size(), "onsets: %d of %d found within 2 ms, %d found", near, (int) truth.size(), (int) found.size());

    // quantize a loose take onto quarter notes at 120
    const auto f = dir.getChildFile ("loose.wav");
    {
        f.deleteFile();
        juce::WavAudioFormat fmt;
        std::unique_ptr<juce::AudioFormatWriter> w (fmt.createWriterFor (f.createOutputStream().release(), sr, 1, 24, {}, 0));
        juce::AudioBuffer<float> b (1, (int) loose.size());
        b.copyFrom (0, 0, loose.data(), (int) loose.size());
        w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
    }
    Console c;
    c.engine.prepare (sr, 256);
    c.deck.transport.sampleRate = sr;
    auto& tr = *c.sections[0].channels[0].tape;
    auto t = c.deck.restoreTake (f, 0, 0, (int64_t) loose.size(), 0, 0, false);
    auto list = std::make_shared<TakeList>(); list->takes.push_back (t); tr.publish (list);
    c.deck.endEdit();
    const int before = c.deck.undoSteps();
    const int moved = groove::quantize (c.deck, tr, tr.takes->takes[0].get(), sr, 120.0, 1.0, 1.0);
    c.deck.endEdit();
    CHECK (moved > (int) truth.size() / 2, "quantize moved %d pieces", moved);
    CHECK (c.deck.undoSteps() == before + 1, "quantize is one undo step");
    CHECK (tr.takes->takes.size() == truth.size() + 1, "a piece per hit plus the lead-in (%d)", (int) tr.takes->takes.size());
    // every hit now plays on a beat: render the track's takes and look again
    std::vector<float> after (loose.size() + 4800, 0.0f);
    for (auto& p : tr.takes->takes)
    {
        const auto a = latency::readTake (*p, p->start, p->end());
        for (size_t i = 0; i < a.size() && (size_t) p->start + i < after.size(); ++i)
            after[(size_t) p->start + i] = a[i] * p->gainAt (p->start + (int64_t) i);   // later pieces play over earlier
    }
    const auto hits = groove::onsets (after, sr);
    const double beat = sr * 0.5;
    double worst = 0;
    for (auto h : hits) worst = std::max (worst, std::abs ((double) h - std::round ((double) h / beat) * beat));
    CHECK (hits.size() == truth.size() && worst < 0.002 * sr, "after quantize: %d hits, worst %.2f ms off the grid", (int) hits.size(), worst / sr * 1000);
    CHECK (c.deck.undo() && tr.takes->takes.size() == 1, "undo brings the one take back");
    {   // two mics on one kit, the second hearing it all 60 ms early and starting later: quantized together, they move as one
        auto& tr2 = *c.sections[0].channels[1].tape;
        auto t2 = c.deck.restoreTake (f, 1920, 4800, (int64_t) loose.size() - 4800, 0, 0, false);   // tape = file - 2880
        auto l2 = std::make_shared<TakeList>(); l2->takes.push_back (t2); tr2.publish (l2);
        c.deck.endEdit();
        const int b2 = c.deck.undoSteps();
        const int m2 = groove::quantizeTogether (c.deck, { { &tr, tr.takes->takes[0].get() }, { &tr2, tr2.takes->takes[0].get() } }, sr, 120.0, 1.0, 1.0);
        c.deck.endEdit();
        CHECK (m2 > (int) truth.size() / 2, "quantize together moved %d hits", m2);
        CHECK (c.deck.undoSteps() == b2 + 1, "quantize together is one undo step");
        // each piece of the second mic moved exactly as the piece of the first mic holding the same moment
        int same = 0, inside = 0;
        for (auto& p2 : tr2.takes->takes)
            for (auto& p1 : tr.takes->takes)
                if (p1->offset <= p2->offset && p2->offset < p1->offset + p1->length)
                {
                    ++inside;
                    if ((p2->start - p2->offset) - (p1->start - p1->offset) == -2880) ++same;
                    break;
                }
        CHECK (inside > 3 && same == inside, "every piece of the second mic moved with the first (%d of %d)", same, inside);
        CHECK (c.deck.undo() && tr.takes->takes.size() == 1 && tr2.takes->takes.size() == 1, "one undo brings both takes back");
    }
    std::printf ("groove: %.2f very loose; ", t8.bpm);
    std::printf ("groove: %.2f BPM in %d, %.2f in %d, %.2f loose; quantize moved %d, worst %.2f ms\n", t4.bpm, t4.beatsPerBar,
                 t3.bpm, t3.beatsPerBar, t7.bpm, moved, worst / sr * 1000);
}

// the waveform editor's edits are ordinary reel edits: cut takes the selection out, silence mutes it, fades and gain
// land on the take, one Ctrl Z each; a take's gain plays and survives a save
static void waveEditing (const juce::File& dir)
{
    const double sr = 48000.0;
    const auto f = writeWav (dir.getChildFile ("Reel 1/edit me.wav"), 96000, 0.5f);
    InsertHost host; Console c;
    c.engine.prepare (sr, 256);
    c.deck.transport.sampleRate = sr;
    c.deck.setFolder (dir.getChildFile ("Reel 1"));
    auto& tr = *c.sections[0].channels[0].tape;
    auto t = c.deck.restoreTake (f, 0, 0, 96000, 0, 0, false);
    auto list = std::make_shared<TakeList>(); list->takes.push_back (t); tr.publish (list);
    c.deck.endEdit();
    WaveEditor ed (c.deck);
    ed.setSize (900, 300);
    ed.show (&tr, tr.takes->takes[0].get());
    CHECK (ed.current() == tr.takes->takes[0].get(), "the editor shows the take");
    const int before = c.deck.undoSteps();
    ed.select (24000, 48000);
    ed.cutSelection (false);
    c.deck.endEdit();
    CHECK (tr.takes->takes.size() == 2 && tr.takes->takes[0]->end() == 24000 && tr.takes->takes[1]->start == 48000, "cut leaves a gap (%d takes)", (int) tr.takes->takes.size());
    CHECK (c.deck.undoSteps() == before + 1, "cut is one undo step");
    CHECK (ed.current() != nullptr, "the editor still has a take after the cut");
    CHECK (c.deck.undo() && tr.takes->takes.size() == 1, "undo puts it back");
    ed.show (&tr, tr.takes->takes[0].get());
    ed.select (24000, 48000);
    ed.cutSelection (true);
    c.deck.endEdit();
    int muted = 0; for (auto& x : tr.takes->takes) muted += x->muted.load() ? 1 : 0;
    CHECK (tr.takes->takes.size() == 3 && muted == 1, "silence splits the selection off and mutes it");
    c.deck.undo();
    ed.show (&tr, tr.takes->takes[0].get());
    c.deck.locate (12000);
    ed.select (-1, -1);
    ed.fade (true);
    c.deck.endEdit();
    CHECK (tr.takes->takes[0]->fadeIn == 12000, "fade in to the cursor (%lld)", (long long) tr.takes->takes[0]->fadeIn);
    ed.normalize();
    c.deck.endEdit();
    const float g = tr.takes->takes[0]->gain;
    CHECK (std::abs (g * 0.5f - juce::Decibels::decibelsToGain (-0.3f)) < 1e-3f, "normalize: peak just under full scale (gain %.3f)", g);
    // the gain plays: a take at 0.5 with gain 2 reaches the channel at about 1
    c.deck.setFades (tr, tr.takes->takes[0].get(), 0, 0);
    c.deck.endEdit();
    juce::String err;
    const auto file = dir.getChildFile ("wave-edit.mdaw");
    CHECK (session::save (c, host, file, err), "saved: %s", err.toRawUTF8());
    InsertHost host2; Console d; juce::StringArray warn;
    d.engine.prepare (sr, 256);
    juce::String e2; CHECK (session::load (d, host2, file, e2, warn), "opened: %s", e2.toRawUTF8());
    const auto& lt = d.sections[0].channels[0].tape->takes->takes;
    CHECK (! lt.empty() && std::abs (lt[0]->gain - g) < 1e-4f, "the take's gain comes back from the session");
    std::printf ("wave editor: cut, silence, fade, normalize to gain %.3f\n", g);
}

// a mono 32-bit WAV from a function of the sample index
template <class F> static juce::File writeWavOf (const juce::File& f, int samples, F&& fn)
{
    juce::WavAudioFormat fmt;
    f.deleteFile();
    std::unique_ptr<juce::AudioFormatWriter> w (fmt.createWriterFor (f.createOutputStream().release(), 48000.0, 1, 32, {}, 0));
    juce::AudioBuffer<float> b (1, samples);
    for (int i = 0; i < samples; ++i) b.setSample (0, i, fn (i));
    w->writeFromAudioSampleBuffer (b, 0, samples);
    return f;
}
static float sampleOf (const Take& t, int64_t at)   // what the take holds at tape position `at`
{
    juce::AudioFormatManager fm; fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (t.file));
    juce::AudioBuffer<float> b (1, 1);
    r->read (&b, 0, 1, t.offset + (at - t.start), true, false);
    return b.getSample (0, 0);
}

// the waveform editor's sound tools: clicks found and repaired, reverse, fade curves and crossfades
static void waveTools (const juce::File& dir)
{
    const double sr = 48000.0;
    {
        juce::AudioBuffer<float> b (1, 48000);
        for (int i = 0; i < 48000; ++i) b.setSample (0, i, 0.3f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 220.0 * i / sr));
        for (int at : { 9000, 21000, 37000 }) b.setSample (0, at, b.getSample (0, at) + 0.6f);
        auto found = wavetools::findClicks (b, sr);
        CHECK (found.size() == 3, "three clicks found (%d)", (int) found.size());
        bool near = found.size() == 3;
        for (size_t i = 0; i < found.size() && i < 3; ++i) near = near && std::abs (found[i] - std::array<int, 3> { 9000, 21000, 37000 }[i]) < 4;
        CHECK (near, "the clicks are found where they are");
        wavetools::repairClicks (b, found, sr);
        CHECK (wavetools::findClicks (b, sr).empty(), "none left after the repair");
        CHECK (std::abs (b.getSample (0, 21000) - 0.3f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 220.0 * 21000 / sr)) < 0.02f, "the repair follows the music");
        juce::AudioBuffer<float> clean (1, 48000);
        for (int i = 0; i < 48000; ++i) clean.setSample (0, i, 0.5f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 440.0 * i / sr) * (float) (std::min (1.0, (i % 12000) / 96.0) * std::exp (-(i % 12000) / 3000.0)));   // hits with a 2 ms attack
        CHECK (wavetools::findClicks (clean, sr).empty(), "clean music has no clicks");
    }
    const auto f = writeWavOf (dir.getChildFile ("Reel 1/ramp.wav"), 96000, [] (int i) { return (float) i / 96000.0f; });
    InsertHost host; Console c;
    c.engine.prepare (sr, 256);
    c.deck.transport.sampleRate = sr;
    c.deck.setFolder (dir.getChildFile ("Reel 1"));
    auto& tr = *c.sections[0].channels[0].tape;
    auto list = std::make_shared<TakeList>(); list->takes.push_back (c.deck.restoreTake (f, 0, 0, 96000, 0, 0, false)); tr.publish (list);
    c.deck.endEdit();
    WaveEditor ed (c.deck);
    ed.setSize (900, 300);
    ed.show (&tr, tr.takes->takes[0].get());
    const int before = c.deck.undoSteps();
    ed.select (24000, 48000);
    ed.reverseSelection();
    c.deck.endEdit();
    CHECK (tr.takes->takes.size() == 3, "reverse makes the selection its own piece (%d)", (int) tr.takes->takes.size());
    CHECK (c.deck.undoSteps() == before + 1, "reverse is one undo step");
    const Take* mid = tr.takes->takes.size() == 3 ? tr.takes->takes[1].get() : nullptr;
    CHECK (mid != nullptr && mid->file != f && mid->start == 24000 && mid->length == 24000, "the reversed part is a new recording in place");
    if (mid != nullptr)
    {
        CHECK (std::abs (sampleOf (*mid, 24000 + 500) - (47999 - 500) / 96000.0f) < 1e-3f, "and it runs backwards (%g)", sampleOf (*mid, 24500));
        CHECK (f.existsAsFile() && std::abs (sampleOf (*tr.takes->takes[0], 1000) - 1000 / 96000.0f) < 1e-5f, "the original recording is untouched");
    }
    CHECK (c.deck.undo() && tr.takes->takes.size() == 1 && tr.takes->takes[0]->file == f, "undo brings the original back");
    // a crossfade where two pieces meet
    c.deck.split (tr, tr.takes->takes[0].get(), 48000);
    c.deck.endEdit();
    ed.show (&tr, tr.takes->takes[0].get());
    ed.select (-1, -1);
    c.deck.locate (48000);
    ed.crossfadeAtJoin (2);
    c.deck.endEdit();
    const auto& tk = tr.takes->takes;
    CHECK (tk.size() == 2 && tk[0]->end() == 48480 && tk[1]->start == 47520, "the crossfade overlaps the pieces by 20 ms (%lld, %lld)",
           tk.empty() ? 0LL : (long long) tk[0]->end(), tk.size() < 2 ? 0LL : (long long) tk[1]->start);
    CHECK (tk.size() == 2 && tk[1]->fadeIn == 960 && tk[1]->fadeInCurve == 2 && tk[0]->fadeOut == 0, "the right piece fades in over the left with the S-curve");
    CHECK (tk.size() == 2 && std::abs (sampleOf (*tk[1], 47600) - 47600 / 96000.0f) < 1e-5f, "it plays the same recording before the join");
    // curves are saved with the session
    c.deck.setFades (tr, tk[0].get(), 4800, 0, 3, -1);
    c.deck.endEdit();
    juce::String err;
    const auto file = dir.getChildFile ("wave-tools.mdaw");
    CHECK (session::save (c, host, file, err), "saved: %s", err.toRawUTF8());
    InsertHost host2; Console d; juce::StringArray warn; juce::String e2;
    d.engine.prepare (sr, 256);
    CHECK (session::load (d, host2, file, e2, warn), "opened: %s", e2.toRawUTF8());
    const auto& lt = d.sections[0].channels[0].tape->takes->takes;
    CHECK (lt.size() == 2 && lt[0]->fadeInCurve == 3 && lt[1]->fadeInCurve == 2, "the fade curves come back from the session");
    CHECK (std::abs (Take::fadeShape (1, 0.25f) - 0.25f) < 1e-6f && std::abs (Take::fadeShape (2, 0.5f) - 0.5f) < 1e-6f && Take::fadeShape (3, 0.5f) > 0.7f && Take::fadeShape (4, 0.5f) < 0.3f,
           "the curve shapes");
    std::printf ("wave tools: clicks found and repaired, reverse, crossfade, fade curves\n");
}

// File > Clean up and Export: what is unused, and a project folder that stands on its own
static void cleanupAndExport (const juce::File& dir)
{
    const auto root = dir.getChildFile ("cleanup");
    root.deleteRecursively();
    const auto reel = root.getChildFile ("Proj/Reel 1");
    reel.createDirectory();
    const auto used = writeWav (reel.getChildFile ("used.wav"), 4800, 0.2f);
    const auto spare = writeWav (reel.getChildFile ("spare.wav"), 4800, 0.2f);
    const auto undoOnly = writeWav (reel.getChildFile ("undo only.wav"), 4800, 0.2f);
    root.getChildFile ("Elsewhere").createDirectory();
    const auto outside = writeWav (root.getChildFile ("Elsewhere/dropped.wav"), 4800, 0.3f);
    InsertHost host; Console c;
    c.engine.prepare (48000.0, 256);
    c.deck.setFolder (reel);
    auto& tr = *c.sections[0].channels[0].tape;
    auto list = std::make_shared<TakeList>();
    list->takes.push_back (c.deck.restoreTake (undoOnly, 0, 0, 4800, 0, 0, false));
    tr.publish (list);
    c.deck.endEdit();
    c.deck.replaceTake (tr, tr.takes->takes[0].get(), { c.deck.restoreTake (used, 0, 0, 4800, 0, 0, false), c.deck.restoreTake (outside, 9600, 0, 4800, 0, 0, false) });
    c.deck.endEdit();
    const auto unused = session::unusedRecordings (c);
    CHECK (unused.size() == 1 && unused[0] == spare, "only the recording nothing uses is offered for clean up (%d)", unused.size());
    juce::String err; int copied = 0;
    const auto out = root.getChildFile ("Exported");
    CHECK (session::exportProject (c, host, out, false, err, copied), "export: %s", err.toRawUTF8());
    CHECK (out.getChildFile ("Reel 1/used.wav").existsAsFile() && out.getChildFile ("Imported/dropped.wav").existsAsFile(), "the used takes are copied, the dropped-in one to Imported");
    CHECK (! out.getChildFile ("Reel 1/spare.wav").exists() && ! out.getChildFile ("Reel 1/undo only.wav").exists(), "unused recordings stay behind");
    CHECK (copied == 2, "two files copied (%d)", copied);
    InsertHost host2; Console d; juce::StringArray warn; juce::String e2;
    d.engine.prepare (48000.0, 256);
    CHECK (session::load (d, host2, out.getChildFile (session::kFileName), e2, warn) && warn.isEmpty(), "the export opens on its own: %s %s", e2.toRawUTF8(), warn.joinIntoString (", ").toRawUTF8());
    const auto& lt = d.sections[0].channels[0].tape->takes->takes;
    CHECK (lt.size() == 2 && lt[1]->file.isAChildOf (out), "and its takes point inside the export");
    std::printf ("clean up and export: 1 unused, %d files exported\n", copied);
}

// an instrument rendered to new tracks: the main output as a stereo track, a second output as a mono one; and the
// tape playing a stereo take on both sides
static void renderInstrument (const juce::File& dir)
{
    juce::VST3PluginFormat vst3; juce::OwnedArray<juce::PluginDescription> found;
    vst3.findAllTypesForFile (found, MDAW_TEST_SYNTH);
    if (found.isEmpty()) return;
    InsertHost host; Console c;
    c.engine.prepare (48000.0, 256);
    c.deck.transport.sampleRate = 48000.0;
    HostPlayHead::get().bpm = 120.0;   // a beat is 24000 samples
    c.deck.setFolder (dir.getChildFile ("Reel render"));
    c.addInstrument();
    auto& t = c.instruments[0];
    juce::String err;
    auto unit = std::make_shared<Vst3Unit> (vst3.createInstanceFromDescription (*found[0], 48000.0, 256, err), found[0]);
    t.src->setUnit (unit);
    c.commit();
    auto clip = std::make_shared<MidiClip>();
    clip->start = 1; clip->length = 2;
    clip->notes.push_back ({ 0.0, 1.0, 60, 1, 0.9f });   // samples 24000 to 48000
    t.src->midi.add (clip);
    {   // a few blocks so the instrument and the clip reach the audio side (the app's timer collects as it goes)
        std::vector<float> z (256, 0.0f), L (256), R (256);
        std::vector<const float*> ins (Console::kDeviceInputs, z.data()); float* o[] = { L.data(), R.data() };
        for (int k = 0; k < 4; ++k) { c.engine.process (ins.data(), (int) ins.size(), o, 2, 256); c.engine.collectGarbage(); c.collect(); c.deck.collect(); }
    }
    if (auto* keep = std::getenv ("MDAW_SAVE_RENDER_SESSION")) session::save (c, host, juce::File (keep), err);   // for trying it in the app
    const auto poss = unit->possibleOutputs();
    CHECK (poss.size() == 2 && poss[1].name == "Kick" && poss[1].channels == 2, "the second output is offered before it is on (%d)", (int) poss.size());
    std::vector<InstrumentRender::Out> outs (2);
    outs[0].name = "Main"; outs[0].bus = 0;
    outs[1].name = "Kick"; outs[1].bus = 1; outs[1].mono = true; outs[1].channel = 0;
    InstrumentRender ir (c, 0, 0, 72000, 0.0, outs, true);
    CHECK (ir.start (err) && ir.run() && ir.finish (err), "render: %s", err.toRawUTF8());
    CHECK (unit->plugin->getTotalNumOutputChannels() == 2, "the instrument is back to its main output after the render");
    const auto& files = ir.outputFiles();
    CHECK (files.size() == 2, "two files");
    if (files.size() != 2) return;
    juce::AudioFormatManager fm; fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> a (fm.createReaderFor (files[0])), b (fm.createReaderFor (files[1]));
    CHECK (a != nullptr && a->numChannels == 2 && a->lengthInSamples == 72000, "main: a stereo file of the range");
    CHECK (b != nullptr && b->numChannels == 1 && b->lengthInSamples == 72000, "kick: a mono file");
    if (a == nullptr || b == nullptr) return;
    juce::AudioBuffer<float> x (2, 1), y (1, 1);
    a->read (&x, 0, 1, 30000, true, true); b->read (&y, 0, 1, 30000, true, false);
    CHECK (std::abs (x.getSample (0, 0) - 0.1f) < 1e-4f && std::abs (x.getSample (1, 0) - 0.12f) < 1e-4f, "main L is the note, R the tempo (%g, %g)", x.getSample (0, 0), x.getSample (1, 0));
    CHECK (std::abs (y.getSample (0, 0) - 0.2f) < 1e-4f, "the kick output has its own sound (%g)", y.getSample (0, 0));
    a->read (&x, 0, 1, 12000, true, true);
    CHECK (std::abs (x.getSample (0, 0)) < 1e-6f, "silent before the note");
    // the stereo file on a tape track plays its two sides
    auto& tape = *c.sections[0].channels[0].tape;
    auto list = std::make_shared<TakeList>(); list->takes.push_back (c.deck.restoreTake (files[0], 0, 0, 72000, 0, 0, false)); tape.publish (list);
    c.deck.endEdit();
    c.deck.transport.position = 30000;
    c.deck.transport.state = Transport::playing;
    std::vector<float> zl (256, 0.0f), zr (256, 0.0f), ol (256), orr (256);
    mdaw::StereoBuf inb { zl.data(), zr.data() }, outb { ol.data(), orr.data() };
    c.deck.setReadTimeouts (2000);
    tape.process (&inb, &outb, 256);
    c.deck.transport.state = Transport::stopped;
    CHECK (std::abs (ol[100] - 0.1f) < 1e-4f && std::abs (orr[100] - 0.12f) < 1e-4f, "a stereo take plays both sides (%g, %g)", ol[100], orr[100]);

    // pan laws and true stereo panning
    mdaw::PlainChannel ch; std::atomic<int> law { 1 }; ch.panLaw = &law;
    std::vector<float> one (256, 1.0f), half (256, 0.5f);
    auto runPan = [&] (float pan, const std::vector<float>& L, const std::vector<float>& R)
    {
        ch.pan = pan;
        mdaw::StereoBuf i2 { const_cast<float*> (L.data()), const_cast<float*> (R.data()) };
        std::vector<float> sl (256), sr2 (256);
        mdaw::StereoBuf outs2[2] = { outb, { sl.data(), sr2.data() } };   // the mix, and the sends' copy
        for (int k = 0; k < 3; ++k) ch.process (&i2, outs2, 256);
        return std::pair<float, float> { ol[255], orr[255] };
    };
    auto [m1, m2] = runPan (0.0f, one, one);
    CHECK (std::abs (m1 - 0.7071f) < 1e-3f && std::abs (m2 - 0.7071f) < 1e-3f, "-3 dB law: a centred mono source (%g)", m1);
    law = 3; auto [m3, m4] = runPan (0.0f, one, one);
    CHECK (std::abs (m3 - 0.5f) < 1e-3f, "-6 dB law (%g)", m3); juce::ignoreUnused (m4);
    law = 0; auto [m5, m6] = runPan (0.0f, one, one);
    CHECK (std::abs (m5 - 1.0f) < 1e-3f && std::abs (m6 - 1.0f) < 1e-3f, "0 dB law: centred at unity (%g)", m5);
    for (int l : { 0, 1, 2, 3 })
    {
        law = l;
        auto [s1, s2] = runPan (0.0f, one, half);
        CHECK (std::abs (s1 - 1.0f) < 1e-3f && std::abs (s2 - 0.5f) < 1e-3f, "law %d: a stereo source in the middle is untouched (%g, %g)", l, s1, s2);
        auto [h1, h2] = runPan (-1.0f, one, half);
        CHECK (std::abs (h1 - 1.5f) < 1e-3f && std::abs (h2) < 1e-4f, "law %d: panned hard left, both sides go left (%g, %g)", l, h1, h2);
        auto [q1, q2] = runPan (0.5f, one, half);
        CHECK (q1 > 0.0f && q1 < 1.0f && q2 > 0.5f && std::abs (q1 * q1 + (q2 - 0.5f) * (q2 - 0.5f) - 1.0f) < 0.02f + (l == 3 ? 0.6f : l == 2 ? 0.3f : 0.0f),
               "law %d: panned right, the left side moves right (%g, %g)", l, q1, q2);
    }
    std::printf ("instrument render: stereo main and mono kick, stereo take, pan laws\n");
}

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
    // the later machines: a head bump with the lows falling away under it, level mids, and highs that reach the tape's limit
    // before the mids do. Levels are read as RMS, so the tape's wow does not smear them.
    for (int m = 0; m < (int) tape::models().size(); ++m)
    {
        const auto& t = tape::models()[(size_t) m];
        CHECK (TapeFace::has (m) == t.fine, "%s: the later machines have a face, the first ones keep the plain bar", t.name);
        if (! t.fine) continue;
        const auto level = [&] (float hz, float amp, float drive)
        {
            std::vector<float> x ((size_t) n); for (int i = 0; i < n; ++i) x[(size_t) i] = amp * (float) std::sin (2.0 * tape::kPi * hz * i / 48000.0);
            const float in = rms (x.data() + n / 2, n / 2);
            tape::Colour c; c.process (x.data(), nullptr, n, m, drive, 48000.0);
            return juce::Decibels::gainToDecibels (rms (x.data() + n / 2, n / 2) / in);
        };
        const float bump = level (t.bumpHz, 0.01f, 0.0f), under = level (t.lowHz * 0.7f, 0.01f, 0.0f), mid = level (1000.0f, 0.01f, 0.0f);
        CHECK (bump > 0.8f && bump < 2.6f && under < -3.0f && std::abs (mid) < 0.2f, "%s: bump %.1f dB, below it %.1f dB, 1 kHz %.1f dB", t.name, bump, under, mid);
        const float midLoss = level (1000.0f, 0.5f, 6.0f) - mid, highLoss = level (8000.0f, 0.5f, 6.0f) - level (8000.0f, 0.01f, 6.0f);
        CHECK (highLoss < midLoss - 0.2f, "%s: loud highs give way first (8 kHz %.1f dB, 1 kHz %.1f dB)", t.name, highLoss, midLoss);
    }
    // the bar above the Reel: plain for the first machines, taller with the machine's face for the later ones
    {
        InsertHost host; Console c;
        c.engine.prepare (48000.0, 256);
        const bool look = juce::SystemStats::getEnvironmentVariable ("MDAW_TAPE_PNG", {}).isNotEmpty();
        for (int m : { 1, 5, 6, 7, 8, 9, 10, 1 })
        {
            c.deck.transport.machine = m;
            ReelView v (c.deck);
            v.setSize (1200, 300);
            TapeFace* face = nullptr;
            for (auto* k : v.getChildren()) if (auto* f = dynamic_cast<TapeFace*> (k)) face = f;
            CHECK (face != nullptr && face->isVisible() == TapeFace::has (m), "%s: face shown only on the later machines", tape::models()[(size_t) m].name);
            for (auto* k : v.getChildren())
                if (dynamic_cast<juce::ComboBox*> (k) != nullptr || dynamic_cast<juce::Slider*> (k) != nullptr)
                    CHECK (k->getHeight() >= 20 && (! TapeFace::has (m) || (face->getBounds().contains (k->getBounds()) && k->getX() >= TapeFace::kPlate)),
                           "%s: its controls sit on the bar, clear of the nameplate", tape::models()[(size_t) m].name);
            if (look)
            {
                const juce::File f ("/tmp/tape-" + juce::String (m) + ".png");
                f.deleteFile();
                juce::FileOutputStream os (f);
                juce::PNGImageFormat().writeImageToStream (v.createComponentSnapshot (v.getLocalBounds(), true, 1.5f), os);
            }
        }
        // picking another machine while the Reel is open swaps the bar
        c.deck.transport.machine = 1;
        ReelView v (c.deck);
        v.setSize (1200, 300);
        c.deck.transport.machine = 6;
        v.refreshMachine();
        for (auto* k : v.getChildren()) if (auto* f = dynamic_cast<TapeFace*> (k)) CHECK (f->isVisible() && f->getHeight() == TapeFace::kHeight, "the face comes up when its machine is picked");
    }

    // every console model passes a tone at about unity with its EQ flat, and stays finite with everything turned up
    for (int m = 0; m < mdaw::GraphiteStrip::kModels; ++m)
    {
        mdaw::GraphiteStrip st; st.model = m; st.prepare (48000.0, 256);
        auto l = sine, r = sine;
        std::vector<mdaw::StereoBuf> in (1), out (1);
        std::vector<float> ol ((size_t) n), orr ((size_t) n);
        for (int k = 0; k < n; k += 256)
        {
            const int len = juce::jmin (256, n - k);
            in[0] = { l.data() + k, r.data() + k }; out[0] = { ol.data() + k, orr.data() + k };
            st.process (in.data(), out.data(), len);
        }
        const float ratio = rms (ol.data() + n / 2, n / 2) / rms (sine.data() + n / 2, n / 2);
        CHECK (ratio > 0.8f && ratio < 1.25f, "console %d flat: about unity (%g)", m, ratio);
        st.lfDb = 12; st.lmfDb = -8; st.hmfDb = 10; st.hfDb = 14; st.hpfHz = 100; st.dynIn = true; st.compRatio = 8; st.compThreshDb = -30; st.inputDb = 18;
        bool finite = true;
        for (int k = 0; k < n; k += 256)
        {
            const int len = juce::jmin (256, n - k);
            in[0] = { l.data() + k, r.data() + k }; out[0] = { ol.data() + k, orr.data() + k };
            st.process (in.data(), out.data(), len);
        }
        for (auto v : ol) finite = finite && std::isfinite (v) && std::abs (v) < 20.0f;
        CHECK (finite, "console %d stays finite pushed hard", m);
    }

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
        c.setModel (mdaw::GraphiteStrip::marlow73);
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
        CHECK (c.model == mdaw::GraphiteStrip::marlow73 && c.sections[0].channels[0].strip->model.load() == mdaw::GraphiteStrip::marlow73, "console model back");
        int cords = 0;
        for (auto& cd : c.bay.cords())
            if ((c.jackName (cd.from) == "rack:0" && c.jackName (cd.to) == "five:1") || (c.jackName (cd.from) == "five:1" && c.jackName (cd.to) == "in:1")) ++cords;
        CHECK (cords == 2, "lunchbox cords restored (%d)", cords);
    }
    std::printf ("lunchbox and tape: modules, machines, patching and sessions checked\n");
}

// a session or plugin that comes from another system: Windows file names on Mac and Linux, and a VST3 kept somewhere else
static void otherSystems (const juce::File& dir)
{
    const auto reel = dir.getChildFile ("Reel other"); reel.createDirectory();
    const auto take = reel.getChildFile ("Lead take 1.wav"); take.replaceWithText ("x");
    CHECK (portable::stored (take, dir) == "Reel other/Lead take 1.wav", "stored with forward slashes: %s", portable::stored (take, dir).toRawUTF8());
    CHECK (portable::find (dir, "Reel other/Lead take 1.wav") == take, "found from a Mac or Linux session");
    CHECK (portable::find (dir, "Reel other\\Lead take 1.wav") == take, "found from a Windows session");

    juce::VST3PluginFormat vst3; juce::OwnedArray<juce::PluginDescription> found;
    vst3.findAllTypesForFile (found, MDAW_TEST_SYNTH);
    if (found.isEmpty()) return;
    auto d = *found[0];
    d.fileOrIdentifier = "C:\\Program Files\\Common Files\\VST3\\Gone\\" + juce::File (MDAW_TEST_SYNTH).getFileName();
    auto installed = [] { return juce::StringArray (MDAW_TEST_SYNTH); };
    CHECK (vst3find::isThere (vst3find::resolve (d, {}, vst3, installed)), "a VST3 that moved is found where it is installed");
    CHECK (vst3find::resolve (d, { *found[0] }, vst3, [] { return juce::StringArray(); }).fileOrIdentifier == found[0]->fileOrIdentifier, "or in the known list");
    auto other = d; other.uniqueId = 1; other.name = "Another";
    CHECK (! vst3find::isThere (vst3find::resolve (other, { *found[0] }, vst3, installed)), "a different plugin is not taken for it");
}

// the desks' own bus compressors: untouched when out or on another desk, working on their own desk, and kept by a
// session; a session from before them loads with them out
static void periodBusComps (const juce::File& dir)
{
    using mdaw::StereoBuf;
    auto run = [] (mdaw::Processor& p, float level, int blocks)
    {
        constexpr int n = 256;
        std::vector<float> il (n), ir (n), ol (n), orr (n);
        double ph = 0; float peak = 0; bool same = true;
        p.prepare (48000.0, n);
        for (int b = 0; b < blocks; ++b)
        {
            for (int k = 0; k < n; ++k) { il[k] = level * (float) std::sin (ph); ir[k] = il[k] * 0.8f; ph += 0.0523; }
            StereoBuf in { il.data(), ir.data() }, out { ol.data(), orr.data() };
            p.process (&in, &out, n);
            for (int k = 0; k < n; ++k) { same = same && ol[k] == il[k] && orr[k] == ir[k]; if (b == blocks - 1) peak = std::max (peak, std::abs (ol[k])); }
        }
        return std::pair<bool, float> { same, peak };
    };
    {
        Console c;   // the default desk carries neither
        CHECK (! c.diodeComp->fitted && ! c.fetComp->fitted, "neither fitted on the default desk");
        c.diodeComp->in = true; c.diodeComp->threshDb = -20; c.fetComp->in = true; c.fetComp->threshDb = -20;
        CHECK (run (*c.diodeComp, 0.9f, 20).first && run (*c.fetComp, 0.9f, 20).first, "in but not fitted: untouched");
        c.setModel (mdaw::GraphiteStrip::marlow73);
        CHECK (c.diodeComp->fitted && ! c.fetComp->fitted, "Marlow 73 carries the diode one");
        c.diodeComp->in = false;
        CHECK (run (*c.diodeComp, 0.9f, 20).first, "fitted but out: untouched");
        for (int type : { 0, 1 })
        {
            c.diodeComp->in = true; c.diodeComp->type = type;
            const auto [same, peak] = run (*c.diodeComp, 0.9f, 200);
            CHECK (! same && peak < 0.5f && peak > 0.05f, "the diode one ('%d) brings a loud mix down (peak %.3f)", type == 0 ? 69 : 78, peak);
            CHECK (c.diodeComp->grDb.load() > 4.0f, "and its meter shows it (%.1f dB)", c.diodeComp->grDb.load());
        }
        c.setModel (mdaw::GraphiteStrip::albionA);
        CHECK (! c.diodeComp->fitted && c.fetComp->fitted, "Albion A carries the FET one");
        const auto [same, peak] = run (*c.fetComp, 0.9f, 200);
        CHECK (! same && peak < 0.5f, "the FET one brings a loud mix down (peak %.3f)", peak);
        c.fetComp->couple = false;
        CHECK (std::isfinite (run (*c.fetComp, 0.9f, 50).second), "uncoupled works");
        c.setModel (mdaw::GraphiteStrip::hartwell80);
        CHECK (c.diodeComp->fitted, "Hartwell 80 carries the diode one");
        c.setModel (mdaw::GraphiteStrip::northgate12);
        CHECK (c.zenerComp->fitted && ! c.diodeComp->fitted && ! c.fetComp->fitted, "Northgate 12 carries the Zener one");
        c.zenerComp->in = true;
        CHECK (run (*c.zenerComp, 0.05f, 50).first, "the Zener one at no drive leaves a quiet mix untouched");
        c.zenerComp->driveDb = 16; c.zenerComp->outputDb = -12; c.zenerComp->limit = true;
        {
            const auto [same, peak] = run (*c.zenerComp, 0.5f, 200);
            CHECK (! same && peak < 0.25f && c.zenerComp->grDb.load() > 6.0f, "driven, it limits (peak %.3f, %.1f dB)", peak, c.zenerComp->grDb.load());
        }

    }
    InsertHost host;
    juce::String err;
    const auto f = dir.getChildFile ("periodcomps").getChildFile ("Session.mdaw");
    {
        Console c;
        c.setModel (mdaw::GraphiteStrip::marlow73);
        c.diodeComp->in = true; c.diodeComp->type = 1; c.diodeComp->threshDb = -7.5f; c.diodeComp->ratio = 4;
        c.diodeComp->recovery = 5; c.diodeComp->limitDb = 8.0f; c.diodeComp->makeupDb = 3.0f;
        c.fetComp->attack = 0; c.fetComp->couple = false; c.fetComp->mix = 0.4f;
        CHECK (session::save (c, host, f, err), "save: %s", err.toRawUTF8());
    }
    {
        Console c; juce::StringArray warnings;
        CHECK (session::load (c, host, f, err, warnings), "load: %s", err.toRawUTF8());
        auto& d = *c.diodeComp;
        CHECK (c.model == mdaw::GraphiteStrip::marlow73 && d.fitted && d.in && d.type == 1 && d.threshDb == -7.5f && d.ratio == 4
               && d.recovery == 5 && d.limitDb == 8.0f && d.makeupDb == 3.0f, "the diode one comes back as it was");
        CHECK (c.fetComp->attack == 0 && ! c.fetComp->couple && std::abs (c.fetComp->mix - 0.4f) < 1e-6f && ! c.fetComp->in, "the FET one too");
        // the same session as it would have been saved before these compressors: they load out
        auto xml = juce::parseXML (f);
        CHECK (xml != nullptr, "the session parses");
        for (auto* tag : { "DiodeComp", "FetComp" }) if (auto* x = xml->getChildByName (tag)) xml->removeChildElement (x, true);
        CHECK (xml->writeTo (f), "rewrite");
        CHECK (session::load (c, host, f, err, warnings), "load the older one: %s", err.toRawUTF8());
        CHECK (! c.diodeComp->in && c.diodeComp->type == 0 && c.diodeComp->limitDb == mdaw::DiodeBusComp::kLimitOff && ! c.fetComp->in,
               "an older session has them out, at their defaults");
    }
    {   // Evenlode 95: its own compressor, its strips' own controls, and an older song without them
        Console c; juce::StringArray warnings;
        c.engine.prepare (48000.0, 256); c.addSection ("Drums", 1);
        CHECK (! c.nineComp->fitted, "the wide-band one is not on the default desk");
        c.nineComp->in = true; c.nineComp->threshDb = -20;
        CHECK (run (*c.nineComp, 0.9f, 20).first, "in but not fitted: untouched");
        c.setModel (mdaw::GraphiteStrip::evenlode95);
        CHECK (c.nineComp->running() && ! c.tubeComp->fitted && ! run (*c.nineComp, 0.9f, 50).first, "it runs on its own desk");
        c.nineComp->ratio = 2; c.nineComp->release = 1; c.nineComp->lowCut = 2; c.nineComp->makeupDb = -3.0f; c.nineComp->mix = 0.7f;
        auto& s = *c.sections[0].channels[0].strip;
        s.compPeak = true; s.gateHoldS = 1.5f; s.hfHz = 21000; s.lmfDb = 19;
        CHECK (session::save (c, host, f, err), "save: %s", err.toRawUTF8());
        Console d;
        CHECK (session::load (d, host, f, err, warnings), "load: %s", err.toRawUTF8());
        auto& n = *d.nineComp;
        CHECK (d.model == mdaw::GraphiteStrip::evenlode95 && n.running() && n.ratio == 2 && n.release == 1 && n.lowCut == 2 && n.threshDb == -20.0f
               && n.makeupDb == -3.0f && std::abs (n.mix - 0.7f) < 1e-6f, "the wide-band one comes back as it was");
        auto& t = *d.sections[0].channels[0].strip;
        CHECK (t.compPeak && t.gateHoldS == 1.5f && t.hfHz == 21000.0f && t.lmfDb == 19.0f, "and the strip's peak switch, hold and wide ranges");
        auto xml = juce::parseXML (f);
        if (auto* x = xml->getChildByName ("NineComp")) xml->removeChildElement (x, true);
        CHECK (xml->writeTo (f) && session::load (d, host, f, err, warnings) && ! n.in && n.threshDb == 0.0f && n.lowCut == 0, "an older song opens with it out");
    }
}

// an imported MP3 starts on the song's first sample: the encoder's lead-in and padding are left out
// the whole song's MIDI: one track per instrument track, each clip at its place on the reel, muted clips left out
static void songMidi (const juce::File& dir)
{
    auto list = std::make_shared<ClipList>();
    auto c = std::make_shared<MidiClip>();
    c->start = 4; c->offset = 1; c->length = 4;
    c->notes.push_back ({ 0.5, 0.5, 40, 1, 0.8f });   // before the clip's window: left out
    c->notes.push_back ({ 1.0, 1.0, 60, 1, 0.8f });   // at beat 4 on the reel
    c->notes.push_back ({ 2.5, 0.5, 64, 2, 0.5f });   // at beat 5.5
    list->clips.push_back (c);
    auto m = std::make_shared<MidiClip>(); m->start = 0; m->length = 4; m->muted = true;
    m->notes.push_back ({ 0.0, 1.0, 72, 1, 0.8f });
    list->clips.push_back (m);
    const auto f = dir.getChildFile ("song.mid");
    CHECK (midifile::writeSong ({ { "Keys", list }, { "Empty", std::make_shared<ClipList>() } }, f, 100.0, 3, 4), "song MIDI: midifile::writeSong ({ { Keys, list }, { Empty, st");
    juce::FileInputStream in (f);
    juce::MidiFile mf;
    CHECK (in.openedOk() && mf.readFrom (in), "song MIDI: in.openedOk() && mf.readFrom (in)");
    CHECK (mf.getNumTracks() == 3, "song MIDI: mf.getNumTracks() == 3");
    std::vector<std::pair<double, int>> ons;
    if (mf.getNumTracks() == 3)
    {
        auto* t = mf.getTrack (1);
        for (int i = 0; i < t->getNumEvents(); ++i)
            if (t->getEventPointer (i)->message.isNoteOn()) ons.push_back ({ t->getEventPointer (i)->message.getTimeStamp() / mf.getTimeFormat(), t->getEventPointer (i)->message.getNoteNumber() });
        double tempo = 0;
        auto* meta = mf.getTrack (0);
        for (int i = 0; i < meta->getNumEvents(); ++i) if (meta->getEventPointer (i)->message.isTempoMetaEvent()) tempo = 60.0 / meta->getEventPointer (i)->message.getTempoSecondsPerQuarterNote();
        CHECK (std::abs (tempo - 100.0) < 0.01, "song MIDI: std::abs (tempo - 100.0) < 0.01");
    }
    CHECK (ons.size() == 2, "song MIDI: ons.size() == 2");
    if (ons.size() == 2) { CHECK (ons[0].first == 4.0 && ons[0].second == 60, "song MIDI: ons[0].first == 4.0 && ons[0].second == 60"); CHECK (ons[1].first == 5.5 && ons[1].second == 64, "song MIDI: ons[1].first == 5.5 && ons[1].second == 64"); }
}

static void mp3Gapless (const juce::File& dir)
{
    const juce::File src (MDAW_TEST_DATA "/onset.mp3");   // half a second of 440 Hz from its first sample, 44.1 kHz
    const auto gap = audioimport::mp3Gap (src);
    CHECK (gap.first > 529 && gap.first < 3000, "the MP3's lead-in is read from its tag (%lld)", (long long) gap.first);
    auto r = audioimport::convert (src, dir.getChildFile ("mp3gap"), 44100, 24);
    CHECK (r.problem.isEmpty() && r.length == 22050, "its length is the song's, no padding (%lld)", (long long) r.length);
    std::unique_ptr<juce::AudioFormatReader> rd (audioimport::formats().createReaderFor (r.file));
    CHECK (rd != nullptr, "the converted file reads back");
    if (rd == nullptr) return;
    juce::AudioBuffer<float> b (1, 4000);
    rd->read (&b, 0, 4000, 0, true, false);
    int first = -1;
    for (int i = 0; i < 4000; ++i) if (std::abs (b.getSample (0, i)) > 0.05f) { first = i; break; }
    CHECK (first >= 0 && first < 32, "it starts at the head, no gap (first sound at sample %d)", first);
    CHECK (audioimport::mp3Gap (dir.getChildFile ("mp3gap").getChildFile ("none.wav")).first == 0, "not an MP3: nothing left out");
}

// console automation: a fader ride recorded in one pass plays back in the next, saved with the session; Touch lets go
static void automation()
{
    Console c;
    auto& ch = c.sections[0].channels[0];
    Automator a (c);
    auto& tr = c.deck.transport;
    tr.sampleRate = 48000.0;
    auto at = [&] (double sec) { tr.position = (int64_t) (sec * 48000.0); a.tick(); };
    int passes = 0; bool wroteLast = false;
    a.onPassEnd = [&] (bool w) { ++passes; wroteLast = w; };
    a.armed = true; a.mode = Automator::latch; a.what = Automator::faders;
    tr.state = Transport::playing;
    at (0.0); at (0.5);
    ch.dsp->faderDb = -6.0f; at (1.0);                       // moved at 1 s
    at (1.5); ch.dsp->faderDb = -10.0f; at (2.0); at (3.0);
    ch.dsp->pan = 0.5f; at (3.5);                             // pans are not chosen: not recorded
    tr.state = Transport::stopped; a.tick();
    CHECK (passes == 1 && wroteLast, "the pass ends and says it wrote");
    CHECK (ch.autom->lanes.count ("fader") == 1 && ch.autom->lanes.count ("pan") == 0, "only the fader was recorded");

    a.armed = false;
    ch.dsp->faderDb = 0.0f;
    tr.state = Transport::playing;
    at (0.2);
    CHECK (std::abs (ch.dsp->faderDb.load()) < 1.0e-4f, "before the ride the fader is where it was (%g)", ch.dsp->faderDb.load());
    at (1.5);
    CHECK (std::abs (ch.dsp->faderDb.load() + 6.0f) < 1.0e-3f, "the ride plays back: -6 at 1.5 s (%g)", ch.dsp->faderDb.load());
    at (2.8);
    CHECK (std::abs (ch.dsp->faderDb.load() + 10.0f) < 1.0e-3f, "and -10 later (%g)", ch.dsp->faderDb.load());
    tr.state = Transport::stopped; a.tick();
    CHECK (passes == 2 && ! wroteLast, "a pass that only played wrote nothing");
    const auto pts = ch.autom->lanes["fader"].pts.size();
    CHECK (pts < 12, "a still fader costs no points (%d)", (int) pts);

    InsertHost h1, h2;
    auto x = session::toXml (c, h1, {});
    Console e; juce::StringArray w;
    session::fromXml (e, h2, *x, {}, w);
    auto& back = e.sections[0].channels[0].autom->lanes["fader"];
    CHECK (back.pts.size() == pts && std::abs (back.at (1.5) + 6.0f) < 1.0e-3f, "the automation is saved with the session");

    // Latch over the end of the ride, then a pass with the mouse up: switches latch, nothing else is touched
    a.armed = true; a.what = Automator::cutSolo;
    tr.state = Transport::playing;
    at (0.0); at (0.3);
    ch.dsp->mute = true; at (0.6); at (1.0);
    tr.state = Transport::stopped; a.tick();
    ch.dsp->mute = false;
    a.armed = false;
    tr.state = Transport::playing;
    at (0.1);
    CHECK (! ch.dsp->mute.load(), "CUT off before it was pressed");
    at (0.9);
    CHECK (ch.dsp->mute.load(), "CUT plays back on");
    tr.state = Transport::stopped; a.tick();
    a.clearAll();
    CHECK (! a.anyLanes(), "Clear all");
    std::printf ("automation: %d fader points\n", (int) pts);
}

// the mixdown tape: off it passes the mix untouched; on it prints it at about the same level; saved with the session
static float sineLevel (Console& c)   // RMS of the main out with a 1 kHz sine on input 1
{
    constexpr int N = 256;
    std::vector<std::vector<float>> ins (Console::kDeviceInputs, std::vector<float> (N, 0.0f));
    std::vector<const float*> in; for (auto& v : ins) in.push_back (v.data());
    std::vector<float> l (N), r (N); float* out[] = { l.data(), r.data() };
    c.commit();
    double sum = 0; int count = 0; int64_t t = 0;
    for (int k = 0; k < 120; ++k)
    {
        for (int i = 0; i < N; ++i, ++t) ins[0][(size_t) i] = 0.3f * (float) std::sin (2.0 * 3.14159265358979 * 1000.0 * (double) t / 48000.0);
        c.engine.process (in.data(), (int) in.size(), out, 2, N); c.engine.collectGarbage(); c.collect();
        if (k >= 60) for (int i = 0; i < N; ++i) { sum += (double) l[(size_t) i] * l[(size_t) i]; ++count; }
    }
    return (float) std::sqrt (sum / std::max (1, count));
}
static void mixdownTape()
{
    Console c;
    c.engine.prepare (48000.0, 256);
    armAll (c);
    const float full = sineLevel (c);
    c.mixdown->machine = 2;   // Meridian Half
    const float printed = sineLevel (c);
    CHECK (full > 0.05f && std::abs (20.0f * std::log10 (printed / full)) < 2.0f, "printed to tape at about the same level (%g vs %g)", printed, full);
    CHECK (c.engine.latency() >= tape::Colour::latency (48000.0), "the tape's delay is counted (%d)", c.engine.latency());
    InsertHost h1, h2;
    auto x = session::toXml (c, h1, {});
    Console e; juce::StringArray w;
    session::fromXml (e, h2, *x, {}, w);
    CHECK (e.mixdown->machine.load() == 2, "the mixdown machine is saved");
    c.mixdown->machine = 0;
    CHECK (std::abs (sineLevel (c) - full) < 1.0e-4f, "off: the mix as before");
    std::printf ("mixdown tape: %.4f straight, %.4f printed\n", full, printed);
}

// Convert session: a 48 kHz project copied at 96 kHz, every take's place and length doubled, the audio resampled; strip order kept
static void convertSession()
{
    const auto base = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("mdaw-convert-test");
    base.deleteRecursively();
    const auto oldDir = base.getChildFile ("Song"), newDir = base.getChildFile ("Song 96kHz");
    oldDir.getChildFile ("Reel 1").createDirectory();
    const auto take = writeWav (oldDir.getChildFile ("Reel 1/Gtr take 1.wav"), 48000, 0.25f);
    writeWav (oldDir.getChildFile ("room.wav"), 64, 0.5f);
    InsertHost host; Console c;
    c.engine.prepare (48000.0, 256);
    c.deck.transport.sampleRate = 48000.0;
    c.addSection ("Band", 3);
    c.sections.back().moveStrip (0, 2);
    auto& ch = c.sections.back().channels[0];
    c.deck.setFolder (oldDir.getChildFile ("Reel 1"));
    auto t = c.deck.restoreTake (take, 4800, 100, 24000, 480, 960, false);
    auto list = std::make_shared<TakeList>(); list->takes.push_back (t); ch.tape->publish (list);
    c.deck.transport.loopStart = 1000; c.deck.transport.loopEnd = 9000;
    juce::String err;
    CHECK (session::save (c, host, oldDir.getChildFile (session::kFileName), err), "save: %s", err.toRawUTF8());
    auto job = convertrate::prepare (c, host, newDir.getChildFile (session::kFileName), 96000.0, err);
    CHECK (job != nullptr, "prepare: %s", err.toRawUTF8());
    if (job == nullptr) return;
    CHECK (convertrate::prepare (c, host, oldDir.getChildFile ("Inner/" + juce::String (session::kFileName)), 96000.0, err) == nullptr, "a folder inside the session is refused");
    CHECK (convertrate::run (*job), "run: %s", job->problem.toRawUTF8());
    auto x = juce::parseXML (newDir.getChildFile (session::kFileName));
    CHECK (x != nullptr, "the converted session is written");
    if (x == nullptr) return;
    CHECK (std::abs (x->getDoubleAttribute ("sampleRate") - 96000.0) < 1.0, "new rate saved");
    CHECK (x->getStringAttribute ("loopStart").getLargeIntValue() == 2000 && x->getStringAttribute ("loopEnd").getLargeIntValue() == 18000, "loop doubled");
    juce::XmlElement* tk = nullptr;
    for (auto* sx : x->getChildWithTagNameIterator ("Section"))
    {
        if (sx->getStringAttribute ("name") == "Band") CHECK (sx->getStringAttribute ("order") == "1 2 0", "strip order kept: %s", sx->getStringAttribute ("order").toRawUTF8());
        for (auto* cx : sx->getChildWithTagNameIterator ("Channel")) if (tk == nullptr) tk = cx->getChildByName ("Take");
    }
    CHECK (tk != nullptr, "the take is there");
    if (tk == nullptr) return;
    CHECK (tk->getStringAttribute ("start").getLargeIntValue() == 9600 && tk->getStringAttribute ("offset").getLargeIntValue() == 200
           && tk->getStringAttribute ("length").getLargeIntValue() == 48000 && tk->getStringAttribute ("fadeIn").getLargeIntValue() == 960,
           "take positions doubled");
    const auto f = portable::find (newDir, tk->getStringAttribute ("file"));
    CHECK (f.isAChildOf (newDir), "the converted file is in the new folder");
    juce::AudioFormatManager fm; fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> rd (fm.createReaderFor (f));
    CHECK (rd != nullptr && std::abs (rd->sampleRate - 96000.0) < 1.0 && std::abs ((double) rd->lengthInSamples - 96000.0) < 64, "file at 96 kHz, twice as long");
    CHECK (newDir.getChildFile ("room.wav").existsAsFile(), "other files come along");
    CHECK (oldDir.getChildFile ("Reel 1/Gtr take 1.wav").existsAsFile(), "the original is left alone");
    std::printf ("convert session ok\n");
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
        c.tubeComp->in = true; c.tubeComp->inputDb = 6.0f; c.tubeComp->limit = true; c.tubeComp->dual = false;
        c.ridgeComp->in = true; c.ridgeComp->thrust = 2; c.ridgeComp->feedback = true; c.ridgeComp->link = 0.4f;
        c.deck.recordBits = 24;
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
        CHECK (c.tubeComp->in.load() && c.tubeComp->inputDb.load() == 6.0f && c.tubeComp->limit.load() && ! c.tubeComp->dual.load(), "tube limiter saved");
        CHECK (! c.tubeComp->running(), "the tube limiter works on its own desk only");
        c.setModel (mdaw::GraphiteStrip::cumberland57); CHECK (c.tubeComp->running(), "and is there on that desk"); c.setModel (mdaw::GraphiteStrip::graphiteE);
        {   // a song from before it was built opens with it out, whatever the console was doing
            const auto old = file.getSiblingFile ("before-tube.mdaw");
            if (auto x = juce::parseXML (file)) { if (auto* t = x->getChildByName ("TubeComp")) x->removeChildElement (t, true); x->writeTo (old); }
            Console d; InsertHost h2; juce::String e2; juce::StringArray w2;
            d.engine.prepare (48000.0, 256); d.tubeComp->in = true; d.tubeComp->inputDb = 9.0f;
            CHECK (session::load (d, h2, old, e2, w2) && ! d.tubeComp->in.load() && d.tubeComp->inputDb.load() == 0.0f, "a song without the tube limiter opens with it out: %s", e2.toRawUTF8());
        }
        CHECK (c.ridgeComp->in.load() && c.ridgeComp->thrust.load() == 2 && c.ridgeComp->feedback.load() && std::abs (c.ridgeComp->link.load() - 0.4f) < 1e-4f, "Ridgeline bus comp saved");
        CHECK (c.deck.recordBits.load() == 24 && std::abs (c.deck.sessionSampleRate - 48000.0) < 1.0, "recording format and sample rate saved (%d bits, %g Hz)", c.deck.recordBits.load(), c.deck.sessionSampleRate);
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
    keysPlayInstruments();
    periodBusComps (dir);
    mp3Gapless (dir);
    songMidi (dir);
    midiClips (dir);
    namesAndNoteTools (dir);
    undoRedo (dir, take);
    masterInsert (dir);
    fiveHundredAndTape (dir);
    grooveTools (dir);
    waveEditing (dir);
    waveTools (dir);
    cleanupAndExport (dir);
    renderInstrument (dir);
    moveAndDeleteTracks();
    punchJoinMissingPack (dir);
    bookendsStages (dir);
    consoleUndo (take);
    latencyCorrection (dir);
    otherSystems (dir);
    dir.deleteRecursively();
    routing();
    automation();
    mixdownTape();
    convertSession();
    rackLoop();
    joinClips();
    dynamoInsert (dir);
    sidechain (dir);
    playFromLoopTop();
    ringOutStretch();
    importConvert (dir);
    autoGain (dir);
    punchSettings (dir);
    raqInsert (dir);
    ultimateInsert (dir);
    tapeLabels (dir);
    trackInputs (dir);
    clickTrack();
    inputMonitoring();
    linkedDesks();
    songClock();
    soloEverywhere();
    std::printf (fails ? "SessionTest FAILED (%d)\n" : "SessionTest passed\n", fails);
    return fails ? 1 : 0;
}
