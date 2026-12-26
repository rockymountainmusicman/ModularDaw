#pragma once

// The console: SECTIONS of channels (Drums, Guitars, Vocals ...), each as large as it needs to be, a mix bus with an
// insert point, a master fader, and the patchbay. Sections and channels can be added and removed while audio runs.
//
// Every jack is normalled so the desk plays with nothing patched:
//   In n  > Tape n            channel n (counted across all sections, left to right) hears device input n, through its
//   Tape n > channel n        tape track: the tape passes the input, records it, or plays it back (TapeDeck.h)
//   Ins n                     the channel's insert send (after the Graphite E EQ and dynamics) to its insert slots
//                             (InsertRack.h); patch it to take the channel through outboard instead
//   channel out > Mix         patch the top jack to take the channel off the mix and send it elsewhere
//   Mix insert send > return  half-normal: patch the top jack to mult the mix off without breaking it
#include "engine/Engine.h"
#include "engine/Patchbay.h"
#include "engine/ConsoleModules.h"
#include "engine/GraphiteE.h"
#include "engine/U47Amp.h"
#include "engine/RadioAmp.h"
#include "engine/RidgeBusComp.h"
#include "engine/DiodeBusComp.h"
#include "engine/FetBusComp.h"
#include "engine/ZenerBusComp.h"
#include "engine/TubeLimiter.h"
#include "engine/NineBusComp.h"
#include "engine/SafetyLimiter.h"
#include "engine/Metronome.h"
#include "TapeDeck.h"
#include "Freeze.h"
#include "Instrument.h"
#include "InsertRack.h"
#include "Utilities.h"   // makeUtility: The Workshop in slot one
#include "Edition.h"
#include "AutomationData.h"
#include "MixdownTape.h"     // the mix printed to a two-track after the master fader   // console automation: the recorded moves of each track

#include <map>

// a track's input: one device input, or two summed into the mono track (a stereo source, or two mics on one part)
struct InputPick final : mdaw::Processor
{
    std::atomic<bool> pair { false };
    int numInputs() const override { return 2; }
    void process (const mdaw::StereoBuf* in, mdaw::StereoBuf* out, int n) override
    {
        if (! pair.load())
            for (int i = 0; i < n; ++i) { out[0].l[i] = in[0].l[i]; out[0].r[i] = in[0].r[i]; }
        else
            for (int i = 0; i < n; ++i)
            {   // -3 dB each, so a stereo source summed to mono stays near its level
                out[0].l[i] = 0.70710678f * (in[0].l[i] + in[1].l[i]);
                out[0].r[i] = 0.70710678f * (in[0].r[i] + in[1].r[i]);
            }
    }
};

struct Console
{
    static constexpr int kDeviceInputs = 64;
    static constexpr int kMaxChannels = 64;

    struct Channel
    {
        std::shared_ptr<mdaw::GraphiteStrip> strip;   // input, filters, dynamics, EQ
        std::shared_ptr<InsertRack> rack;             // insert slots
        std::shared_ptr<mdaw::PlainChannel> dsp;      // pan, fader, mute, meter
        std::shared_ptr<TapeTrack> tape;
        std::shared_ptr<mdaw::SendNode> sends;       // aux sends 1-4, to aux buses 1-4
        std::shared_ptr<FreezePlayer> freeze;         // plays the track's render in place of its strip and inserts when frozen
        std::shared_ptr<InputPick> pick;              // the device input(s) the In jack carries
        int inA = -1, inB = -1;                       // inA: device input (0-based), -1 = the channel's own number, -2 = none; inB: summed with it
        int wiredA = -3, wiredB = -3, pickNode = -1;
        std::string label;                            // the name given on the reel; empty = "<section> n"
        int node = -1, stripNode = -1, rackNode = -1, tapeNode = -1, sendNode = -1, freezeNode = -1, inPair = -1, tapePair = -1, insPair = -1, outPair = -1;
        uint32_t route = 0;                           // the assign keys: bit k = also into bus k after the fader; kOffMix = not into the mix
        std::shared_ptr<autom::TrackAuto> autom = std::make_shared<autom::TrackAuto>();   // its automation (Automation.h)
    };
    // the assign keys (route): bits 0-7 send the track, after its fader and pan, into that bus as a group; this bit
    // takes it off the main mix, so it is heard only through its group(s)
    static constexpr uint32_t kOffMix = 1u << 8;

    // An aux bus: sums its sends and its "in" jack, then a full Graphite E strip, inserts and a fader, normalled to the mix.
    struct Bus
    {
        std::string name;
        std::shared_ptr<mdaw::SumNode> sum;
        std::shared_ptr<mdaw::GraphiteStrip> strip;
        std::shared_ptr<InsertRack> rack;
        std::shared_ptr<mdaw::PlainChannel> dsp;
        std::shared_ptr<FreezePlayer> freeze;   // plays the bus's render in place of its strip and inserts when frozen
        int sumNode = -1, stripNode = -1, rackNode = -1, freezeNode = -1, node = -1, inPair = -1, outPair = -1;
        std::shared_ptr<autom::TrackAuto> autom = std::make_shared<autom::TrackAuto>();
    };
    static constexpr int kMaxBuses = 8;
    std::vector<Bus> buses;

    // An outboard unit in the 19-inch rack: one VST3, NAM, IR or utility, with open jacks of its own on the patchbay
    // (top = its output, bottom = its input). Nothing reaches it until it is patched, as with real outboard.
    struct Outboard
    {
        std::shared_ptr<InsertRack> rack;   // slot 0 holds the unit
        int node = -1, pair = -1;
    };
    static constexpr int kMaxOutboard = 24;
    std::vector<Outboard> outboard;

    // The 500-series lunchbox (Lunchbox.h): ten slots, always there, each with open jacks "500 n" like outboard
    static constexpr int kLunchSlots = 10;

    // which console every strip sounds and looks like (GraphiteStrip::Model): picked from the console's tab menu
    // each edition opens on its own desk: Modular DAW on the Graphite E, Ridgeline 16 on the Ridgeline
    static constexpr int kDefaultModel = edition::deskModel;   // Edition.h: Graphite E, or the desk the app is
    int model = kDefaultModel;
    void setModel (int m)
    {
        model = std::clamp (m, 0, mdaw::GraphiteStrip::kModels - 1);
        for (auto& sec : sections) for (auto& ch : sec.channels) ch.strip->model = model;
        for (auto& b : buses) b.strip->model = model;
        for (auto& t : instruments) t.strip->model = model;
        diodeComp->fitted = hasDiodeComp (model);
        fetComp->fitted = hasFetComp (model);
        zenerComp->fitted = hasZenerComp (model);
        tubeComp->fitted = hasTubeComp (model);
        nineComp->fitted = hasNineComp (model);
    }
    static bool hasZenerComp (int m) { return m == mdaw::GraphiteStrip::northgate12; }   // Northgate 12's Zener limiter
    static bool hasFetComp (int m) { return m == mdaw::GraphiteStrip::albionA; }   // Albion A's FET bus limiter
    // the British desks with the diode-bridge bus compressor across their mix bus (DiodeBusComp.h)
    static bool hasDiodeComp (int m) { return m == mdaw::GraphiteStrip::marlow73 || m == mdaw::GraphiteStrip::hartwell80; }
    std::array<Outboard, kLunchSlots> lunchbox;

    // An instrument track: a VST3 instrument played from MIDI, then a full Graphite E strip, inserts, aux sends and a
    // fader. Jacks: "Syn n" (the instrument's raw output, normalled into the strip) and "Inst n" (after the fader,
    // normalled into the mix); patch Inst n or Syn n into a tape track's In to record it.
    struct Instrument
    {
        std::string name;
        std::shared_ptr<InstrumentNode> src;
        std::shared_ptr<mdaw::GraphiteStrip> strip;
        std::shared_ptr<InsertRack> rack;
        std::shared_ptr<mdaw::PlainChannel> dsp;
        std::shared_ptr<mdaw::SendNode> sends;
        std::shared_ptr<FreezePlayer> freeze;   // plays the track's render in place of its instrument, strip and inserts
        int srcNode = -1, stripNode = -1, rackNode = -1, node = -1, sendNode = -1, freezeNode = -1, srcPair = -1, outPair = -1;
        uint32_t route = 0;                     // the assign keys, as on a channel
        std::shared_ptr<autom::TrackAuto> autom = std::make_shared<autom::TrackAuto>();
    };
    static constexpr int kMaxInstruments = 16;
    std::vector<Instrument> instruments;
    struct Section
    {
        std::string name; std::vector<Channel> channels;
        std::vector<int> order;   // where each strip stands on the console, left to right (channel indexes); empty: in number order
        // the order, always every channel once (channels added since go on the right)
        std::vector<int> shown() const
        {
            std::vector<int> v; std::vector<bool> seen (channels.size(), false);
            for (int k : order) if (k >= 0 && k < (int) channels.size() && ! seen[(size_t) k]) { v.push_back (k); seen[(size_t) k] = true; }
            for (int k = 0; k < (int) channels.size(); ++k) if (! seen[(size_t) k]) v.push_back (k);
            return v;
        }
        // moves channel k's strip to place `to` (0 = far left)
        void moveStrip (int k, int to)
        {
            auto v = shown();
            auto it = std::find (v.begin(), v.end(), k);
            if (it == v.end()) return;
            v.erase (it);
            v.insert (v.begin() + std::clamp (to, 0, (int) v.size()), k);
            bool natural = true; for (int i = 0; i < (int) v.size(); ++i) natural = natural && v[(size_t) i] == i;
            order = natural ? std::vector<int>() : v;
        }
    };

    TapeDeck deck;
    mdaw::Engine engine { kDeviceInputs, 1 };
    mdaw::Patchbay bay { engine.graph() };
    std::vector<Section> sections;

    std::shared_ptr<mdaw::MasterFader> master = std::make_shared<mdaw::MasterFader>();
    std::shared_ptr<autom::TrackAuto> masterAuto = std::make_shared<autom::TrackAuto>();   // the master fader's automation
    std::shared_ptr<mdaw::GraphiteBusComp> busComp = std::make_shared<mdaw::GraphiteBusComp>();
    // Ridgeline 16's own bus compressor, right after the Graphite one (each passes the mix untouched when out; each
    // app shows its own, so in practice one of them works)
    std::shared_ptr<mdaw::RidgeBusComp> ridgeComp = std::make_shared<mdaw::RidgeBusComp>();
    // Marlow 73's and Hartwell 80's diode-bridge bus compressor, between the two (it runs only on those desks)
    std::shared_ptr<mdaw::DiodeBusComp> diodeComp = std::make_shared<mdaw::DiodeBusComp>();
    int diodeCompNode = -1;
    // Albion A's FET bus limiter, after the diode one (it runs only on that desk)
    std::shared_ptr<mdaw::FetBusComp> fetComp = std::make_shared<mdaw::FetBusComp>();
    int fetCompNode = -1;
    // Northgate 12's Zener bus limiter, after the FET one (it runs only on that desk)
    std::shared_ptr<mdaw::ZenerBusComp> zenerComp = std::make_shared<mdaw::ZenerBusComp>();
    int zenerCompNode = -1;
    mdaw::Metronome click;   // the click track: monitors only, never in a bounce (Metronome.h)
    int ridgeCompNode = -1;
    // Cumberland 57's tube limiter: only that desk has it, so on the others it passes the mix untouched whatever its switch says
    std::shared_ptr<mdaw::TubeLimiter> tubeComp = std::make_shared<mdaw::TubeLimiter>();
    static bool hasTubeComp (int m) { return m == mdaw::GraphiteStrip::cumberland57; }
    int tubeCompNode = -1;
    // Evenlode 95's bus compressor, after the tube one (it runs only on that desk)
    std::shared_ptr<mdaw::NineBusComp> nineComp = std::make_shared<mdaw::NineBusComp>();
    static bool hasNineComp (int m) { return m == mdaw::GraphiteStrip::evenlode95; }
    int nineCompNode = -1;
    std::shared_ptr<InsertRack> masterRack = std::make_shared<InsertRack>();   // the master's plugin (slot 0), after the bus comp
    // the brick wall at the very end of the main out, after the master fader (SafetyLimiter.h)
    std::shared_ptr<mdaw::SafetyLimiter> safety = std::make_shared<mdaw::SafetyLimiter>();
    int safetyNode = -1;
    std::shared_ptr<mdaw::MixdownTape> mixdown = std::make_shared<mdaw::MixdownTape>();   // between the master fader and the safety
    // Bookends (engine/Bookends.h): the booster at every track's input and the Fetzer Valve after the master fader, on
    // one switch (Modular DAW's trial, December 26; off unless switched on, and saved with the session)
    std::atomic<bool> bookends { false };
    // Push (Bookends.h): one master amount that drives every track's booster and the Fetzer harder, the loudness held
    // even, like a console's heat (dB, 0 = as before; saved with the session)
    std::atomic<float> bookendsPush { 0.0f };
    // where the booster sits: 0 at every track's input (the Fetzer after the master fader), 1 both together after the
    // master fader (the test Umberto asked for, December 26). Saved with the session.
    std::atomic<int> bookendsWhere { 0 };
    // after the Fetzer, in this order: the U47 microphone amplifier, then the Telefunken radio amplifier (Umberto: "I hear
    // harmonics, in both of them, that I wish I could hear together"). Each has its own switch and drive knob (dB):
    // U47 0 normal .. 12 hot, radio 0 .. 18 hot, in tenths of a dB. The radio also has an amount, 0 to 100%: how much of
    // it sits under the U47 ("just a thin skin of what it does underneath the whole thing with the 47"); 100% is the plain
    // series chain. They open where Umberto dialled them in on the knob page: U47 6.3 dB, radio 0.6 dB, amount 33%. Both off by default, so songs saved before sound the same. Saved with the session.
    std::atomic<bool> u47On { false }, radioOn { false };
    std::atomic<float> outputDrive { 6.3f }, radioDrive { 0.6f }, radioAmount { 0.33f };
    static constexpr float kOutputDriveMax = 12.0f, kRadioDriveMax = 18.0f, kU47DriveStart = 6.3f, kRadioDriveStart = 0.6f, kRadioAmountStart = 0.33f;
    struct OutputStage final : mdaw::Processor
    {
        const std::atomic<bool>* u47On = nullptr;
        const std::atomic<bool>* radioOn = nullptr;
        const std::atomic<float>* drive = nullptr;
        const std::atomic<float>* radioDrive = nullptr;
        const std::atomic<float>* radioAmount = nullptr;
        mdaw::u47::Amp u47;
        mdaw::radioamp::StereoRadioAmp radio;
        void prepare (double r, int) override
        {
            rate = r; u47.prepare (rate); radio.prepare (rate); w = 0.0;
            fade = 1.0 / (0.03 * rate); glide = 1.0 - std::exp (-1.0 / (0.01 * rate));
        }
        void process (const mdaw::StereoBuf* in, mdaw::StereoBuf* out, int n) override
        {
            if (out[0].l != in[0].l) std::copy (in[0].l, in[0].l + n, out[0].l);
            if (out[0].r != in[0].r) std::copy (in[0].r, in[0].r + n, out[0].r);
            u47.run (out[0].l, out[0].r, n, u47On != nullptr && u47On->load(), drive != nullptr ? (double) drive->load() : (double) kU47DriveStart);
            const bool on = radioOn != nullptr && radioOn->load();
            if (! on && w <= 0.0) return;   // off: a plain wire, no delay
            const double driveDb = radioDrive != nullptr ? (double) radioDrive->load() : (double) kRadioDriveStart;
            const double want = std::clamp (radioAmount != nullptr ? (double) radioAmount->load() : (double) kRadioAmountStart, 0.0, 1.0);
            if (w <= 0.0) { radio.reset(); for (auto& d : line) d.fill (0.0f); at = 0; amount = want; }
            // the radio runs on a copy of the U47's output and comes out 64 samples late, so the U47's own sound waits
            // for it before the two are mixed: out = u + amount * (radio(u) - u)
            for (int done = 0; done < n; done += kChunk)
            {
                const int m = std::min (kChunk, n - done);
                float* ch[2] = { out[0].l + done, out[0].r + done };
                for (int c = 0; c < 2; ++c) std::copy (ch[c], ch[c] + m, wet[c].data());
                radio.run (wet[0].data(), wet[1].data(), m, true, driveDb);
                for (int i = 0; i < m; ++i)
                {
                    w = on ? std::min (1.0, w + fade) : std::max (0.0, w - fade);
                    amount += (want - amount) * glide;
                    for (int c = 0; c < 2; ++c)
                    {
                        const float now = ch[c][i], late = line[c][(size_t) at];
                        line[c][(size_t) at] = now;
                        const double mixed = late + amount * (wet[c][(size_t) i] - late);
                        ch[c][i] = (float) (now + (mixed - now) * w);
                    }
                    at = (at + 1) % kLate;
                }
            }
        }
        static constexpr int kLate = mdaw::radioamp::StereoRadioAmp::latency, kChunk = 512;
        std::array<std::array<float, (size_t) kLate>, 2> line {};
        std::array<std::array<float, (size_t) kChunk>, 2> wet {};
        double rate = 48000.0, w = 0.0, fade = 0.001, glide = 0.002, amount = 0.3;
        int at = 0;
    };
    std::shared_ptr<OutputStage> outputStageDsp = std::make_shared<OutputStage>();
    int outputStageNode = -1;
    std::shared_ptr<mdaw::bookends::MasterFetzer> fetzer = std::make_shared<mdaw::bookends::MasterFetzer>();
    int fetzerNode = -1;
    int mixdownNode = -1;
    int mixSum = -1, busCompNode = -1, masterRackNode = -1, masterNode = -1, insertPair = -1, mults = 2;

    ~Console()
    {
        // a frozen bus reads its file through the deck's disk thread, and the deck is destroyed before the buses
        // (members go in reverse order), so the buses let go of their readers first
        buses.clear();
        deck.setMidiTracks ({});
        auto& ph = HostPlayHead::get();
        if (ph.state.load() == &deck.transport.state) { ph.state = nullptr; ph.position = nullptr; ph.sampleRate = nullptr; }
    }

    Console()
    {
        auto& ph = HostPlayHead::get();   // plugins follow this console's tape
        ph.state = &deck.transport.state; ph.position = &deck.transport.position; ph.sampleRate = &deck.transport.sampleRate;
        engine.setThreads (mdaw::Engine::suggestedThreads());   // independent channels and buses run on several cores
        auto& g = engine.graph();
        mixSum = engine.add (std::make_shared<mdaw::SumNode>(), "Mix");
        busCompNode = engine.add (busComp, "Bus comp");
        masterRackNode = engine.add (masterRack, "Master insert");
        masterNode = engine.add (master, "Master");
        g.connect ({ { mixSum, 0 }, { busCompNode, 0 } });
        ridgeCompNode = engine.add (ridgeComp, "Ridgeline bus comp");
        diodeCompNode = engine.add (diodeComp, "Diode bus comp");
        g.connect ({ { busCompNode, 0 }, { diodeCompNode, 0 } });
        fetCompNode = engine.add (fetComp, "FET bus comp");
        g.connect ({ { diodeCompNode, 0 }, { fetCompNode, 0 } });
        zenerCompNode = engine.add (zenerComp, "Zener bus comp");
        g.connect ({ { fetCompNode, 0 }, { zenerCompNode, 0 } });
        tubeComp->fitted = hasTubeComp (model);
        tubeCompNode = engine.add (tubeComp, "Tube limiter");
        g.connect ({ { zenerCompNode, 0 }, { tubeCompNode, 0 } });
        nineComp->fitted = hasNineComp (model);
        nineCompNode = engine.add (nineComp, "Wide-band bus comp");
        g.connect ({ { tubeCompNode, 0 }, { nineCompNode, 0 } });
        g.connect ({ { nineCompNode, 0 }, { ridgeCompNode, 0 } });
        g.connect ({ { ridgeCompNode, 0 }, { masterRackNode, 0 } });
        safetyNode = engine.add (safety, "Safety limiter");
        mixdownNode = engine.add (mixdown, "Mixdown tape");
        fetzer->on = &bookends; fetzer->pushDb = &bookendsPush; fetzer->where = &bookendsWhere;
        fetzerNode = engine.add (fetzer, "Fetzer");
        g.connect ({ { masterNode, 0 }, { fetzerNode, 0 } });
        outputStageDsp->u47On = &u47On; outputStageDsp->radioOn = &radioOn; outputStageDsp->drive = &outputDrive; outputStageDsp->radioDrive = &radioDrive; outputStageDsp->radioAmount = &radioAmount;
        outputStageNode = engine.add (outputStageDsp, "Output stage");
        g.connect ({ { fetzerNode, 0 }, { outputStageNode, 0 } });
        g.connect ({ { outputStageNode, 0 }, { mixdownNode, 0 } });
        g.connect ({ { mixdownNode, 0 }, { safetyNode, 0 } });
        g.connect ({ { safetyNode, 0 }, { engine.outputNode(), 0 } });
        insertPair = bay.addPair ({ "Mix ins", { masterRackNode, 0 }, { masterNode, 0 }, mdaw::Normal::halfNormal });
        for (int m = 0; m < mults; ++m) bay.addMult (std::make_shared<mdaw::MultNode>());
        addSection ("Tracks", 8);
        for (auto& u : lunchbox)
        {
            u.rack = std::make_shared<InsertRack>();
            u.node = engine.add (u.rack, "500 slot");
            u.pair = bay.addPair ({ "", { u.node, 0 }, { u.node, 0 }, mdaw::Normal::open });
        }
        renumber();
        diodeComp->fitted = hasDiodeComp (model);
        fetComp->fitted = hasFetComp (model);
        zenerComp->fitted = hasZenerComp (model);
        deck.onRename = [this] (bool midi, int index, const std::string& name) { renameTrack (midi, index, name); };
    }

    // a name typed on the reel: tape track `index` counts across all sections, or instrument track `index`.
    // An empty name gives a tape track back its "<section> n" name.
    void renameTrack (bool midi, int index, const std::string& name)
    {
        if (index < 0) return;
        if (midi)
        {
            if (index >= (int) instruments.size()) return;
            instruments[(size_t) index].name = name.empty() ? "Inst " + std::to_string (index + 1) : name;
        }
        else
        {
            auto* ch = channelAt (index);
            if (ch == nullptr) return;
            ch->label = name;
        }
        renumber();
    }

    void refreshNames() { renumber(); }

    // Solo. Tracks, instruments and aux buses share one count (soloAny): while anything is soloed, whatever is not
    // soloed falls silent, except what the solo needs to be heard as it is in the mix:
    //   a soloed track keeps the aux buses it sends to (its reverb stays), and
    //   a soloed aux bus keeps the tracks that send to it or are patched into it (so the bus has something to play).
    // soloTracks and soloBuses count the solos by kind, for the UI.
    std::atomic<int> soloAny { 0 }, soloTracks { 0 }, soloBuses { 0 };
    std::atomic<int> panLaw { 0 };   // every fader's pan law (mdaw::PlainChannel::lawGains), saved with the session
    void clearSolos()
    {
        for (auto& s : sections) for (auto& ch : s.channels) ch.dsp->solo = false;
        for (auto& t : instruments) t.dsp->solo = false;
        for (auto& b : buses) b.dsp->solo = false;
        recountSolos();
    }
    // after a solo, a send level or a cord changes, and after tracks come and go (the app also calls it on its timer)
    void recountSolos()
    {
        int t = 0, nb = 0;
        std::vector<char> busSolo (buses.size(), 0), busFed (buses.size(), 0);
        for (size_t k = 0; k < buses.size(); ++k) { busSolo[k] = buses[k].dsp->solo.load() ? 1 : 0; nb += busSolo[k]; }

        // which buses a track feeds: its aux sends (send k feeds bus k) and cords from its out jack into a bus in jack
        auto feeds = [this] (const mdaw::SendNode* sends, int outPair, size_t bus, uint32_t route)
        {
            if (routedTo (route, bus)) return true;
            if (sends != nullptr && bus < (size_t) mdaw::SendNode::kSends && sends->levelDb[bus].load() > -89.0f) return true;
            for (auto& c : bay.cords())
                if (c.from.kind == mdaw::Jack::top && c.from.index == outPair
                    && c.to.kind == mdaw::Jack::bottom && c.to.index == buses[bus].inPair) return true;
            return false;
        };
        auto track = [&] (mdaw::PlainChannel& dsp, const mdaw::SendNode* sends, int outPair, uint32_t route)
        {
            const bool soloed = dsp.solo.load();
            t += soloed ? 1 : 0;
            bool implied = false;
            for (size_t k = 0; k < buses.size(); ++k)
                if (feeds (sends, outPair, k, route))
                {
                    if (soloed) busFed[k] = 1;
                    if (busSolo[k]) implied = true;
                }
            dsp.implied = implied;
        };
        for (auto& s : sections) for (auto& ch : s.channels) track (*ch.dsp, ch.sends.get(), ch.outPair, ch.route);
        for (auto& i : instruments) track (*i.dsp, i.sends.get(), i.outPair, i.route);
        for (size_t k = 0; k < buses.size(); ++k) buses[k].dsp->implied = busFed[k] != 0;
        soloTracks = t; soloBuses = nb; soloAny = t + nb;
    }

    Channel* channelAt (int index)
    {
        for (auto& s : sections)
        {
            if (index < (int) s.channels.size()) return &s.channels[(size_t) index];
            index -= (int) s.channels.size();
        }
        return nullptr;
    }

    int totalChannels() const
    {
        int n = 0;
        for (auto& s : sections) n += (int) s.channels.size();
        return n;
    }

    int room() const { return kMaxChannels - totalChannels(); }

    // returns false if there is no room for that many channels
    bool addSection (const std::string& name, int count)
    {
        if (count < 1 || count > room()) return false;
        sections.push_back ({ name.empty() ? "Section " + std::to_string (sections.size() + 1) : name, {} });
        return addChannels ((int) sections.size() - 1, count);
    }

    bool addChannels (int section, int count)
    {
        if (section < 0 || section >= (int) sections.size() || count < 1 || count > room()) return false;
        for (int i = 0; i < count; ++i)
        {
            Channel ch;
            ch.strip = std::make_shared<mdaw::GraphiteStrip>(); ch.strip->model = model; ch.strip->bookends = &bookends; ch.strip->boost.pushDb = &bookendsPush; ch.strip->bookendsWhere = &bookendsWhere;
            ch.rack = std::make_shared<InsertRack>();
            ch.dsp = std::make_shared<mdaw::PlainChannel>();
            ch.tape = std::make_shared<TapeTrack> (deck.transport);
            ch.stripNode = engine.add (ch.strip, "Strip");
            ch.rackNode = engine.add (ch.rack, "Inserts");
            ch.node = engine.add (ch.dsp, "Fader");
            ch.tapeNode = engine.add (ch.tape, "Tape");
            ch.sends = std::make_shared<mdaw::SendNode>();
            ch.sends->mute = &ch.dsp->mute;
            ch.sends->channel = ch.dsp.get();
            ch.dsp->soloCount = &soloAny; ch.dsp->panLaw = &panLaw; ch.dsp->onSolo = [this] { recountSolos(); };
            ch.sendNode = engine.add (ch.sends, "Sends");
            ch.freeze = std::make_shared<FreezePlayer> (deck.transport);
            ch.freezeNode = engine.add (ch.freeze, "Freeze");
            engine.graph().connect ({ { ch.rackNode, 0 }, { ch.freezeNode, 0 } });
            engine.graph().connect ({ { ch.freezeNode, 0 }, { ch.node, 0 } });
            engine.graph().connect ({ { ch.freezeNode, 0 }, { ch.sendNode, 0 } });   // pre-fader
            engine.graph().connect ({ { ch.node, 1 }, { ch.sendNode, 1 } });       // post-fader (also when SENDS ONLY)
            ch.pick = std::make_shared<InputPick>();
            ch.pickNode = engine.add (ch.pick, "Input");
            ch.inPair = bay.addPair ({ "", { ch.pickNode, 0 }, { ch.tapeNode, 0 }, mdaw::Normal::normalled });
            ch.tapePair = bay.addPair ({ "", { ch.tapeNode, 0 }, { ch.stripNode, 0 }, mdaw::Normal::normalled });
            ch.insPair = bay.addPair ({ "", { ch.stripNode, 0 }, { ch.rackNode, 0 }, mdaw::Normal::normalled });
            ch.outPair = bay.addPair ({ "", { ch.node, 0 }, { mixSum, 0 }, mdaw::Normal::normalled });
            sections[(size_t) section].channels.push_back (ch);
        }
        renumber();
        return true;
    }

    // removes the section's last channel; an emptied section goes too
    void removeChannel (int section)
    {
        if (section < 0 || section >= (int) sections.size()) return;
        auto& chans = sections[(size_t) section].channels;
        if (! chans.empty()) { drop (chans.back()); chans.pop_back(); }
        if (chans.empty()) sections.erase (sections.begin() + section);
        renumber();
    }

    // removes channel k of the section, wherever it is (the strips to its right move up one); an emptied section goes too
    void removeChannelAt (int section, int k)
    {
        if (section < 0 || section >= (int) sections.size()) return;
        auto& sec = sections[(size_t) section];
        if (k < 0 || k >= (int) sec.channels.size()) return;
        drop (sec.channels[(size_t) k]);
        sec.channels.erase (sec.channels.begin() + k);
        if (! sec.order.empty())
        {
            std::vector<int> v;
            for (int i : sec.order) if (i != k) v.push_back (i > k ? i - 1 : i);
            sec.order = v;
        }
        if (sec.channels.empty()) sections.erase (sections.begin() + section);
        renumber();
    }

    // moves the track at place `from` (counting every channel, left to right) so that it stands at place `to`, with
    // everything on it: its takes, strip, plugins, sends, cords and name. A track moved past a section's edge joins the
    // section it lands in. The console strips follow (Umberto, December 26: shuffle tracks in the reel).
    bool moveChannel (int from, int to)
    {
        const int total = totalChannels();
        if (from < 0 || from >= total || to < 0 || to >= total || from == to) return false;
        auto locate = [this] (int index, int& sec, int& k)
        {
            for (sec = 0; sec < (int) sections.size(); ++sec)
            {
                if (index < (int) sections[(size_t) sec].channels.size()) { k = index; return; }
                index -= (int) sections[(size_t) sec].channels.size();
            }
        };
        int fs = 0, fk = 0;
        locate (from, fs, fk);
        auto& src = sections[(size_t) fs];
        Channel moving = src.channels[(size_t) fk];
        src.channels.erase (src.channels.begin() + fk);
        if (! src.order.empty())
        {
            std::vector<int> v;
            for (int i : src.order) if (i != fk) v.push_back (i > fk ? i - 1 : i);
            src.order = v;
        }
        const bool emptied = src.channels.empty();
        // where it goes, counted without it: before the track now at `to` (moving up), or after it (moving down)
        int ts = 0, tk = 0;
        if (to > from)
        {
            locate (to - 1, ts, tk);   // the track it lands below
            ++tk;
        }
        else locate (to, ts, tk);
        auto& dst = sections[(size_t) ts];
        tk = std::clamp (tk, 0, (int) dst.channels.size());
        dst.channels.insert (dst.channels.begin() + tk, moving);
        if (! dst.order.empty())
        {
            std::vector<int> v;
            bool placed = false;
            for (int i : dst.order)
            {
                if (! placed && i == tk) { v.push_back (tk); placed = true; }   // shown where the track it displaced was
                v.push_back (i >= tk ? i + 1 : i);
            }
            if (! placed) v.push_back (tk);
            dst.order = v;
        }
        if (emptied && src.channels.empty()) sections.erase (sections.begin() + fs);
        renumber();
        commit();
        return true;
    }

    // the same for instrument tracks (their MIDI, instrument, strip and plugins go with them)
    bool moveInstrument (int from, int to)
    {
        const int n = (int) instruments.size();
        if (from < 0 || from >= n || to < 0 || to >= n || from == to) return false;
        {
            const juce::SpinLock::ScopedLockType sl (midiLock);
            auto t = instruments[(size_t) from];
            instruments.erase (instruments.begin() + from);
            instruments.insert (instruments.begin() + to, t);
        }
        renumber();
        commit();
        return true;
    }

    void removeSection (int section)
    {
        if (section < 0 || section >= (int) sections.size()) return;
        for (auto& ch : sections[(size_t) section].channels) drop (ch);
        sections.erase (sections.begin() + section);
        renumber();
    }

    void renameSection (int section, const std::string& name)
    {
        if (section < 0 || section >= (int) sections.size() || name.empty()) return;
        sections[(size_t) section].name = name;
        renumber();
    }

    // the order the patchbay shows its pairs: inputs, channel outs, mix insert
    std::vector<int> displayPairs() const
    {
        std::vector<int> v;
        for (auto& s : sections) for (auto& c : s.channels) v.push_back (c.inPair);
        for (auto& s : sections) for (auto& c : s.channels) v.push_back (c.tapePair);
        for (auto& s : sections) for (auto& c : s.channels) v.push_back (c.insPair);
        for (auto& s : sections) for (auto& c : s.channels) v.push_back (c.outPair);
        for (auto& b : buses) v.push_back (b.inPair);
        for (auto& b : buses) v.push_back (b.outPair);
        for (auto& i : instruments) v.push_back (i.srcPair);
        for (auto& i : instruments) v.push_back (i.outPair);
        for (auto& u : outboard) v.push_back (u.pair);
        v.push_back (insertPair);
        return v;
    }

    void commit() { recountSolos(); updateMonitoring(); engine.commit(); }

    // ---- each track's input ----
    // the device input a channel at `position` (0-based, across sections) takes: its own number unless one was picked
    static int inputA (const Channel& c, int position) { return c.inA == -1 ? position : c.inA; }

    // wires the channel's input picker to the chosen device input(s); only what changed is rewired
    void wireInput (Channel& c, int position)
    {
        int a = inputA (c, position), b = c.inB;
        if (a < 0 || a >= kDeviceInputs) { a = -2; b = -2; }
        if (b < 0 || b >= kDeviceInputs || b == a) b = -2;
        if (a == c.wiredA && b == c.wiredB) return;
        auto& g = engine.graph();
        if (c.wiredA >= 0) g.disconnect ({ engine.inputNode(), c.wiredA }, { c.pickNode, 0 });
        if (c.wiredB >= 0) g.disconnect ({ engine.inputNode(), c.wiredB }, { c.pickNode, 1 });
        if (a >= 0) g.connect ({ { engine.inputNode(), a }, { c.pickNode, 0 } });
        if (b >= 0) g.connect ({ { engine.inputNode(), b }, { c.pickNode, 1 } });
        c.pick->pair = b >= 0;
        c.wiredA = a; c.wiredB = b;
    }

    // message thread: picks channel `index`'s input (a: device input or -1 its own number or -2 none; b: a second one
    // summed with it, or -1)
    void setInput (int index, int a, int b)
    {
        int n = 0;
        for (auto& s : sections)
            for (auto& c : s.channels)
                if (n++ == index) { c.inA = a; c.inB = b; wireInput (c, index); commit(); return; }
    }

    // the device input(s) channel `index` takes now: first, second (-2 if none)
    std::pair<int, int> inputsOf (int index) const
    {
        int n = 0;
        for (auto& s : sections) for (auto& c : s.channels) if (n++ == index) return { c.wiredA, c.wiredB };
        return { -2, -2 };
    }

    // ---- input monitoring ----
    // A device input is heard only when its track is armed (through the console) or on DIR (direct monitoring). DIR
    // takes the input straight from the interface to the monitor outs in the audio callback, before the console: no
    // plugin delay, inserts, strip, fader, bus or master, only the interface's own converter and buffer time. The
    // track still records it. Bounces and renders never have it (they do not run the callback).
    std::array<std::atomic<bool>, kDeviceInputs> directIn {};

    // message thread (after patching, and from the window's timer): which device input each tape track hears
    void updateMonitoring()
    {
        std::map<int, std::pair<int, int>> inputOfPair;   // a channel's In pair -> the device input(s) it carries
        for (auto& s : sections) for (auto& c : s.channels) inputOfPair[c.inPair] = { c.wiredA, c.wiredB };
        std::array<bool, kDeviceInputs> on {};
        for (auto& s : sections)
            for (auto& c : s.channels)
            {
                std::pair<int, int> src { -1, -1 };
                if (bay.normalActive (c.inPair)) src = inputOfPair[c.inPair];
                for (auto& cord : bay.cords())
                    if (cord.to.kind == mdaw::Jack::bottom && cord.to.index == c.inPair
                        && cord.from.kind == mdaw::Jack::top && inputOfPair.count (cord.from.index) > 0)
                        src = inputOfPair[cord.from.index];
                c.tape->liveInput = src.first >= 0;
                for (int d : { src.first, src.second })
                    if (d >= 0 && d < kDeviceInputs && c.tape->direct.load()) on[(size_t) d] = true;
            }
        for (int k = 0; k < kDeviceInputs; ++k) directIn[(size_t) k] = on[(size_t) k];
    }

    // audio thread: adds the DIR inputs to the monitor outs (1 and 2), each in the middle at unity, with a 5 ms fade
    // in and out so the key does not click
    void directMonitor (const float* const* in, int numIn, float* const* out, int numOut, int n, double sr)
    {
        if (numOut < 1 || out[0] == nullptr) return;
        float* r = numOut > 1 && out[1] != nullptr ? out[1] : nullptr;
        const float step = (float) (1.0 / std::max (1.0, 0.005 * sr));
        for (int k = 0; k < std::min (numIn, kDeviceInputs); ++k)
        {
            float& g = directGain[(size_t) k];
            const float target = directIn[(size_t) k].load() && ! deck.transport.interfaceMonitor.load() ? 1.0f : 0.0f;
            if (g == 0.0f && target == 0.0f) continue;
            if (in[k] == nullptr) { g = target; continue; }
            for (int i = 0; i < n; ++i)
            {
                g = g < target ? std::min (target, g + step) : std::max (target, g - step);
                const float x = in[k][i] * g;
                out[0][i] += x;
                if (r != nullptr) r[i] += x;
            }
        }
    }
    std::array<float, kDeviceInputs> directGain {};   // audio thread

    // after the assign keys (route) or the sends changed: wires them again (call commit() afterwards)
    void rewireRoutes() { rewireSends(); }

    // ---- aux buses ----
    bool addBus (const std::string& name = {})
    {
        if ((int) buses.size() >= kMaxBuses) return false;
        Bus b;
        b.name = name.empty() ? "Aux " + std::to_string (buses.size() + 1) : name;
        b.sum = std::make_shared<mdaw::SumNode>();
        b.strip = std::make_shared<mdaw::GraphiteStrip>(); b.strip->model = model;
        b.rack = std::make_shared<InsertRack>();
        b.dsp = std::make_shared<mdaw::PlainChannel>();
        b.dsp->soloCount = &soloAny; b.dsp->panLaw = &panLaw; b.dsp->onSolo = [this] { recountSolos(); };
        b.freeze = std::make_shared<FreezePlayer> (deck.transport);
        auto& g = engine.graph();
        b.sumNode = engine.add (b.sum, "Bus in");
        b.stripNode = engine.add (b.strip, "Bus strip");
        b.rackNode = engine.add (b.rack, "Bus inserts");
        b.freezeNode = engine.add (b.freeze, "Bus freeze");
        b.node = engine.add (b.dsp, "Bus fader");
        g.connect ({ { b.sumNode, 0 }, { b.stripNode, 0 } });
        g.connect ({ { b.stripNode, 0 }, { b.rackNode, 0 } });
        g.connect ({ { b.rackNode, 0 }, { b.freezeNode, 0 } });
        g.connect ({ { b.freezeNode, 0 }, { b.node, 0 } });
        b.inPair = bay.addPair ({ "", { -1, 0 }, { b.sumNode, 0 }, mdaw::Normal::open });
        b.outPair = bay.addPair ({ "", { b.node, 0 }, { mixSum, 0 }, mdaw::Normal::normalled });
        buses.push_back (b);
        renumber();
        return true;
    }

    // The Workshop in slot one of every channel, instrument and bus, and in the Master insert, wherever that slot is
    // empty: a placeholder that passes the sound through and costs nothing until its window is opened (WorkshopUnit.h)
    void ensureWorkshops()
    {
        // it waits switched off (Umberto, December 23: a new session starts clean, and The Workshop runs only when
        // someone turns it on); Open in the slot's menu turns it on. A bypassed unit costs nothing.
        auto fill = [] (InsertRack& r)
        {
            if (r.units()[0] != nullptr) return;
            auto u = makeUtility ("Workshop");
            if (u != nullptr) u->bypassed = true;
            r.set (0, u);
        };
        for (auto& s : sections) for (auto& ch : s.channels) fill (*ch.rack);
        for (auto& t : instruments) fill (*t.rack);
        for (auto& b : buses) fill (*b.rack);
        fill (*masterRack);
    }

    // ---- keys (sidechains) ----
    // Any insert rack can be keyed by an aux bus: the bus, after its strip and inserts and before its fader, is wired
    // to the rack's key input, and TheDynamo, the Cascade Comp or a VST3 with a sidechain input there listens to it.
    // Pull the bus fader down (or mute it) to keep a key bus out of the mix; the key still flows. The engine runs the bus
    // first and lines it up with the track. A key that would close a loop (the track feeds the same bus) is refused.
    struct KeyedRack { InsertRack* rack; int node; const mdaw::SendNode* sends = nullptr; };
    std::vector<KeyedRack> keyableRacks()
    {
        std::vector<KeyedRack> v;
        for (auto& s : sections) for (auto& ch : s.channels) v.push_back ({ ch.rack.get(), ch.rackNode, ch.sends.get() });
        for (auto& b : buses) v.push_back ({ b.rack.get(), b.rackNode });
        for (auto& t : instruments) v.push_back ({ t.rack.get(), t.rackNode, t.sends.get() });
        for (auto& u : outboard) v.push_back ({ u.rack.get(), u.node });
        for (auto& u : lunchbox) if (u.rack != nullptr) v.push_back ({ u.rack.get(), u.node });
        return v;
    }

    // message thread: key the rack from bus (or -1 for none). false (nothing changes) if it would loop. Commit afterwards.
    bool setKey (InsertRack& rack, int bus)
    {
        int node = -1;
        const mdaw::SendNode* sends = nullptr;
        for (auto& k : keyableRacks()) if (k.rack == &rack) { node = k.node; sends = k.sends; }
        if (node < 0) return false;
        if (bus >= 0 && bus < mdaw::SendNode::kSends && sends != nullptr && sends->levelDb[(size_t) bus].load() > -89.0f)
            return false;   // the track's own send to that bus is up: it feeds the bus it would be keyed by
        auto& g = engine.graph();
        const int before = rack.keyBus.load();
        std::vector<mdaw::Cable> old;
        for (auto& c : g.wireCables()) if (c.to == mdaw::PortRef { node, 1 }) old.push_back (c);
        for (auto& c : old) g.disconnect (c.from, c.to);
        if (bus < 0 || bus >= (int) buses.size())
        {
            rack.keyBus = -1; rack.keyListen = false;
            if (before >= 0) rewireSends();
            return bus < 0;
        }
        rack.keyBus = bus;
        rewireSends();
        if (! g.connect ({ { buses[(size_t) bus].freezeNode, 0 }, { node, 1 } }))
        {
            rack.keyBus = before;
            rewireSends();
            for (auto& c : old) g.connect (c);
            return false;
        }
        return true;
    }

    // wires every rack's key from its keyBus (after a session or a paste set them); one that would loop is turned off
    void applyKeys()
    {
        for (auto& k : keyableRacks())
        {
            const int bus = k.rack->keyBus.load();
            if (! setKey (*k.rack, bus)) setKey (*k.rack, -1);
        }
    }

    void removeBus (int i)
    {
        if (i < 0 || i >= (int) buses.size()) return;
        for (auto& k : keyableRacks())   // keys from later buses move down with them; this bus's keys go
        {
            const int kb = k.rack->keyBus.load();
            if (kb == i) { k.rack->keyBus = -1; k.rack->keyListen = false; }
            else if (kb > i) k.rack->keyBus = kb - 1;
        }
        auto drop = [i] (uint32_t& r)   // assigned to this bus: no longer; later buses move down
        {
            const uint32_t below = r & ((1u << i) - 1u), above = (r & 0xffu) >> (i + 1);
            r = (r & kOffMix) | below | (above << i);
        };
        for (auto& sec : sections) for (auto& ch : sec.channels) drop (ch.route);
        for (auto& t : instruments) drop (t.route);
        auto& b = buses[(size_t) i];
        bay.removePair (b.inPair); bay.removePair (b.outPair);
        for (int id : { b.sumNode, b.stripNode, b.rackNode, b.freezeNode, b.node }) engine.graph().remove (id);
        bay.dropDeadCords();
        buses.erase (buses.begin() + i);
        renumber();
    }

    // ---- instrument tracks ----
    bool addInstrument (const std::string& name = {})
    {
        if ((int) instruments.size() >= kMaxInstruments) return false;
        Instrument t;
        t.name = name.empty() ? "Inst " + std::to_string (instruments.size() + 1) : name;
        t.src = std::make_shared<InstrumentNode> (deck.transport);
        t.strip = std::make_shared<mdaw::GraphiteStrip>(); t.strip->model = model; t.strip->bookends = &bookends; t.strip->boost.pushDb = &bookendsPush; t.strip->bookendsWhere = &bookendsWhere;
        t.rack = std::make_shared<InsertRack>();
        t.dsp = std::make_shared<mdaw::PlainChannel>();
        t.sends = std::make_shared<mdaw::SendNode>();
        t.sends->mute = &t.dsp->mute;
        t.sends->channel = t.dsp.get();
        t.dsp->soloCount = &soloAny; t.dsp->panLaw = &panLaw; t.dsp->onSolo = [this] { recountSolos(); };
        auto& g = engine.graph();
        t.srcNode = engine.add (t.src, "Instrument");
        t.stripNode = engine.add (t.strip, "Inst strip");
        t.rackNode = engine.add (t.rack, "Inst inserts");
        t.node = engine.add (t.dsp, "Inst fader");
        t.sendNode = engine.add (t.sends, "Inst sends");
        t.freeze = std::make_shared<FreezePlayer> (deck.transport);
        t.freezeNode = engine.add (t.freeze, "Inst freeze");
        g.connect ({ { t.stripNode, 0 }, { t.rackNode, 0 } });
        g.connect ({ { t.rackNode, 0 }, { t.freezeNode, 0 } });
        g.connect ({ { t.freezeNode, 0 }, { t.node, 0 } });
        g.connect ({ { t.freezeNode, 0 }, { t.sendNode, 0 } });
        g.connect ({ { t.node, 1 }, { t.sendNode, 1 } });
        t.srcPair = bay.addPair ({ "", { t.srcNode, 0 }, { t.stripNode, 0 }, mdaw::Normal::normalled });
        t.outPair = bay.addPair ({ "", { t.node, 0 }, { mixSum, 0 }, mdaw::Normal::normalled });
        {
            const juce::SpinLock::ScopedLockType sl (midiLock);   // a MIDI keyboard may be playing the list right now
            instruments.push_back (t);
        }
        renumber();
        return true;
    }

    void removeInstrument (int i)
    {
        if (i < 0 || i >= (int) instruments.size()) return;
        auto& t = instruments[(size_t) i];
        bay.removePair (t.srcPair); bay.removePair (t.outPair);
        for (int id : { t.srcNode, t.stripNode, t.rackNode, t.node, t.sendNode, t.freezeNode }) engine.graph().remove (id);
        bay.dropDeadCords();
        {
            const juce::SpinLock::ScopedLockType sl (midiLock);
            instruments.erase (instruments.begin() + i);
        }
        renumber();
    }

    // MIDI thread: notes go to every instrument track that is listening
    // (the lock keeps a hardware keyboard's thread off the list while an instrument track is added or removed)
    void midiIn (const juce::MidiMessage& m)
    {
        const juce::SpinLock::ScopedLockType sl (midiLock);
        for (auto& t : instruments) t.src->addMessage (m);
    }
    juce::SpinLock midiLock;

    // ---- outboard rack ----
    bool addOutboard()
    {
        if ((int) outboard.size() >= kMaxOutboard) return false;
        Outboard u;
        u.rack = std::make_shared<InsertRack>();
        u.node = engine.add (u.rack, "Outboard");
        u.pair = bay.addPair ({ "", { u.node, 0 }, { u.node, 0 }, mdaw::Normal::open });
        outboard.push_back (u);
        renumber();
        return true;
    }

    void removeOutboard (int i)
    {
        if (i < 0 || i >= (int) outboard.size()) return;
        bay.removePair (outboard[(size_t) i].pair);
        engine.graph().remove (outboard[(size_t) i].node);
        bay.dropDeadCords();
        outboard.erase (outboard.begin() + i);
        renumber();
    }

    // moves a unit up (-1) or down (+1) the rack; its cords go with it
    void moveOutboard (int i, int dir)
    {
        const int j = i + dir;
        if (i < 0 || j < 0 || i >= (int) outboard.size() || j >= (int) outboard.size()) return;
        std::swap (outboard[(size_t) i], outboard[(size_t) j]);
        renumber();
    }

    // removes every section, bus and outboard unit (sessions rebuild the console from scratch)
    void clear()
    {
        while (! outboard.empty()) removeOutboard ((int) outboard.size() - 1);
        while (! instruments.empty()) removeInstrument ((int) instruments.size() - 1);
        while (! buses.empty()) removeBus ((int) buses.size() - 1);
        while (! sections.empty()) removeSection ((int) sections.size() - 1);
        for (auto c : bay.cords()) bay.unpatch (c.from, c.to);
    }

    std::vector<Channel*> allChannels()
    {
        std::vector<Channel*> v;
        for (auto& s : sections) for (auto& c : s.channels) v.push_back (&c);
        return v;
    }

    // patchbay jacks by role, so saved cords survive pair numbering: "in:3", "tape:3", "ins:3", "out:3", "mixins", "mult:1"
    std::string jackName (const mdaw::Jack& j)
    {
        if (j.kind == mdaw::Jack::mult) return "mult:" + std::to_string (j.index);
        if (j.index == insertPair) return "mixins";
        for (size_t b = 0; b < buses.size(); ++b)
        {
            if (j.index == buses[b].inPair)  return "busin:" + std::to_string (b);
            if (j.index == buses[b].outPair) return "bus:" + std::to_string (b);
        }
        for (size_t u = 0; u < outboard.size(); ++u)
            if (j.index == outboard[u].pair) return "rack:" + std::to_string (u);
        for (size_t u = 0; u < lunchbox.size(); ++u)
            if (j.index == lunchbox[u].pair) return "five:" + std::to_string (u);
        for (size_t t = 0; t < instruments.size(); ++t)
        {
            if (j.index == instruments[t].srcPair) return "syn:" + std::to_string (t);
            if (j.index == instruments[t].outPair) return "inst:" + std::to_string (t);
        }
        int n = 0;
        for (auto* c : allChannels())
        {
            if (j.index == c->inPair)   return "in:" + std::to_string (n);
            if (j.index == c->tapePair) return "tape:" + std::to_string (n);
            if (j.index == c->insPair)  return "ins:" + std::to_string (n);
            if (j.index == c->outPair)  return "out:" + std::to_string (n);
            ++n;
        }
        return {};
    }

    bool jackFromName (const std::string& name, bool top, mdaw::Jack& out)
    {
        using J = mdaw::Jack;
        const auto colon = name.find (':');
        const std::string role = name.substr (0, colon);
        const int n = colon == std::string::npos ? 0 : std::atoi (name.c_str() + colon + 1);
        if (role == "mult") { if (n < 0 || n >= mults) return false; out = { J::mult, n }; return true; }
        const auto kind = top ? J::top : J::bottom;
        if (role == "mixins") { out = { kind, insertPair }; return true; }
        if (role == "busin" || role == "bus")
        {
            if (n < 0 || n >= (int) buses.size()) return false;
            out = { kind, role == "bus" ? buses[(size_t) n].outPair : buses[(size_t) n].inPair };
            return true;
        }
        if (role == "syn" || role == "inst")
        {
            if (n < 0 || n >= (int) instruments.size()) return false;
            out = { kind, role == "syn" ? instruments[(size_t) n].srcPair : instruments[(size_t) n].outPair };
            return true;
        }
        if (role == "five")
        {
            if (n < 0 || n >= kLunchSlots) return false;
            out = { kind, lunchbox[(size_t) n].pair };
            return true;
        }
        if (role == "rack")
        {
            if (n < 0 || n >= (int) outboard.size()) return false;
            out = { kind, outboard[(size_t) n].pair };
            return true;
        }
        auto chans = allChannels();
        if (n < 0 || n >= (int) chans.size()) return false;
        const auto* c = chans[(size_t) n];
        const int pair = role == "in" ? c->inPair : role == "tape" ? c->tapePair : role == "ins" ? c->insPair : role == "out" ? c->outPair : -1;
        if (pair < 0) return false;
        out = { kind, pair };
        return true;
    }

    // message thread, from a timer: frees insert units the audio thread has let go of
    void collect()
    {
        for (auto& s : sections) for (auto& c : s.channels) { c.rack->collect(); c.freeze->collect(); }
        for (auto& b : buses) { b.rack->collect(); b.freeze->collect(); }
        for (auto& u : outboard) u.rack->collect();
        for (auto& u : lunchbox) u.rack->collect();
        for (auto& t : instruments) { t.src->collect(); t.rack->collect(); t.freeze->collect(); }
        for (auto* f : freezes()) f->updateLoop();
    }

    // ---- freezing: a bus, a channel or an instrument track rendered to a file that plays in place of its plugins ----
    struct FreezeRef { enum Kind { bus, channel, instrument } kind = bus; int index = 0; };   // channel: across all sections
    struct FreezeTarget
    {
        std::string name;
        FreezePlayer* player = nullptr;
        std::vector<mdaw::Processor*> bypass;   // what the file replaces
    };
    FreezeTarget target (FreezeRef r)
    {
        FreezeTarget t;
        if (r.kind == FreezeRef::bus && r.index >= 0 && r.index < (int) buses.size())
        {
            auto& b = buses[(size_t) r.index];
            t = { b.name.empty() ? "Aux " + std::to_string (r.index + 1) : b.name, b.freeze.get(), { b.strip.get(), b.rack.get() } };
        }
        else if (r.kind == FreezeRef::channel)
        {
            auto all = allChannels();
            if (r.index >= 0 && r.index < (int) all.size())
                t = { "Track " + std::to_string (r.index + 1), all[(size_t) r.index]->freeze.get(), { all[(size_t) r.index]->strip.get(), all[(size_t) r.index]->rack.get() } };
        }
        else if (r.kind == FreezeRef::instrument && r.index >= 0 && r.index < (int) instruments.size())
        {
            auto& i = instruments[(size_t) r.index];
            t = { i.name, i.freeze.get(), { i.src.get(), i.strip.get(), i.rack.get() } };
        }
        return t;
    }
    std::vector<FreezePlayer*> freezes()
    {
        std::vector<FreezePlayer*> v;
        for (auto& s : sections) for (auto& c : s.channels) v.push_back (c.freeze.get());
        for (auto& b : buses) v.push_back (b.freeze.get());
        for (auto& t : instruments) v.push_back (t.freeze.get());
        return v;
    }

private:
    void drop (const Channel& ch)
    {
        bay.removePair (ch.inPair);
        bay.removePair (ch.tapePair);
        bay.removePair (ch.insPair);
        bay.removePair (ch.outPair);
        engine.graph().remove (ch.node);
        engine.graph().remove (ch.stripNode);
        engine.graph().remove (ch.rackNode);
        engine.graph().remove (ch.sendNode);
        engine.graph().remove (ch.tapeNode);
        engine.graph().remove (ch.pickNode);
        engine.graph().remove (ch.freezeNode);
        bay.dropDeadCords();
    }

    // send k of every channel feeds aux bus k
    void rewireSends()
    {
        auto& g = engine.graph();
        std::vector<std::pair<int, const InsertRack*>> senders;
        for (auto& s : sections) for (auto& c : s.channels) senders.push_back ({ c.sendNode, c.rack.get() });
        for (auto& t : instruments) senders.push_back ({ t.sendNode, t.rack.get() });
        for (auto [node, rack] : senders)
            for (int k = 0; k < mdaw::SendNode::kSends; ++k)
            {
                for (auto& b : buses) g.disconnect ({ node, k }, { b.sumNode, 0 });
                // a track keyed by bus k can't also feed it (that would be a loop): that one send is left unwired
                if (k < (int) buses.size() && rack->keyBus.load() != k) g.connect ({ { node, k }, { buses[(size_t) k].sumNode, 0 } });
            }
        applyRoutes();
    }

    // the assign keys: each track's output (after fader and pan) into the buses it is assigned to, and off the mix
    // when kOffMix is set. A track keyed by a bus can't feed it; a route that would close a loop is left unwired.
    void applyRoutes()
    {
        auto& g = engine.graph();
        bool normals = false;
        auto one = [&] (int node, int outPair, uint32_t route, const InsertRack* rack)
        {
            if (node < 0) return;
            for (auto& b : buses) g.disconnect ({ node, 0 }, { b.sumNode, 0 });
            bool wired = false;
            for (int k = 0; k < (int) buses.size() && k < 8; ++k)
                if ((route >> k) & 1u && rack->keyBus.load() != k && g.connect ({ { node, 0 }, { buses[(size_t) k].sumNode, 0 } })) wired = true;
            // off the mix only while a group really carries it, so a track is never lost
            const auto want = (route & kOffMix) != 0 && wired ? mdaw::Normal::open : mdaw::Normal::normalled;
            if (outPair >= 0 && bay.pair (outPair).normal != want) { bay.pair (outPair).normal = want; normals = true; }
        };
        for (auto& s : sections) for (auto& c : s.channels) one (c.node, c.outPair, c.route, c.rack.get());
        for (auto& t : instruments) one (t.node, t.outPair, t.route, t.rack.get());
        if (normals) bay.apply();
    }
    // is the track assigned to bus k (and so feeds it)?
    static bool routedTo (uint32_t route, size_t k) { return k < 8 && ((route >> k) & 1u) != 0; }

    static std::string shortName (const std::string& s)
    {
        return s.substr (0, std::min<size_t> (s.size(), 5));
    }

    // channel n hears device input n; labels follow the sections
    void renumber()
    {
        recountSolos();
        std::vector<TapeDeck::TrackRef> refs;
        int n = 0;
        for (auto& s : sections)
            for (size_t k = 0; k < s.channels.size(); ++k, ++n)
            {
                auto& in = bay.pair (s.channels[k].inPair);
                in.source = { s.channels[k].pickNode, 0 };
                wireInput (s.channels[k], n);
                in.label = "In " + std::to_string (n + 1);
                bay.pair (s.channels[k].tapePair).label = "Tape " + std::to_string (n + 1);
                bay.pair (s.channels[k].insPair).label = "Ins " + std::to_string (n + 1);
                bay.pair (s.channels[k].outPair).label = shortName (s.name) + " " + std::to_string (k + 1);
                refs.push_back ({ s.channels[k].tape.get(), s.channels[k].label.empty() ? s.name + " " + std::to_string (k + 1) : s.channels[k].label });
            }
        deck.setTracks (refs);
        std::vector<TapeDeck::MidiRef> midiRefs;
        for (auto& t : instruments) midiRefs.push_back ({ &t.src->midi, t.name });
        deck.setMidiTracks (midiRefs);
        for (size_t b = 0; b < buses.size(); ++b)
        {
            bay.pair (buses[b].inPair).label = "A" + std::to_string (b + 1) + " in";
            bay.pair (buses[b].outPair).label = "Aux " + std::to_string (b + 1);
        }
        for (size_t u = 0; u < outboard.size(); ++u) bay.pair (outboard[u].pair).label = "Rack " + std::to_string (u + 1);
        for (size_t u = 0; u < lunchbox.size(); ++u) if (lunchbox[u].rack != nullptr) bay.pair (lunchbox[u].pair).label = "500 " + std::to_string (u + 1);
        for (size_t t = 0; t < instruments.size(); ++t)
        {
            bay.pair (instruments[t].srcPair).label = "Syn " + std::to_string (t + 1);
            bay.pair (instruments[t].outPair).label = "Inst " + std::to_string (t + 1);
        }
        rewireSends();
        bay.apply();
    }
};
