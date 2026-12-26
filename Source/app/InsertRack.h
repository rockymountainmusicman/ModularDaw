#pragma once
#include "CrashLog.h"

// Insert slots. Every channel has an insert point after its EQ and dynamics with two slots, and each slot holds one of:
//   VST3   a plugin, run in the console's process (its editor opens in its own window)
//   NAM    a Neural Amp Modeler capture, mono in and out, with input and output level and an EQ before and after, run at its own rate
//   IR     an impulse response (cabinet, room, reverb), mono or stereo, with a wet / dry mix
// Slots report their latency, and the graph delays every other path to the mix to match.
// Units are created and destroyed on the message thread; the audio thread only processes them.
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include "engine/Graph.h"
#include "engine/Handoff.h"
#include "engine/ConsoleModules.h"
#include "engine/Resampler.h"
#include "NAM/get_dsp.h"
#include "nam/NamFace.h"   // The Workshop's effects folder

#include <array>

// What plugins see of the tape: tempo, time signature, play / record state and position, so a drum machine or a
// delay synced to the tempo follows the transport. The console points it at its transport when it starts.
struct HostPlayHead final : juce::AudioPlayHead
{
    std::atomic<double> bpm { 120.0 };
    std::atomic<int> numerator { 4 }, denominator { 4 };
    std::atomic<const std::atomic<int>*> state { nullptr };            // Transport::state (0 stopped, 1 playing, 2 recording)
    std::atomic<const std::atomic<int64_t>*> position { nullptr };     // Transport::position, in samples
    std::atomic<const std::atomic<double>*> sampleRate { nullptr };

    static HostPlayHead& get() { static HostPlayHead h; return h; }

    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo info;
        const auto* st = state.load(); const auto* pos = position.load(); const auto* rate = sampleRate.load();
        const double sr = rate != nullptr ? std::max (1.0, rate->load()) : 48000.0;
        const int64_t samples = pos != nullptr ? pos->load() : 0;
        const double tempo = std::clamp (bpm.load(), 20.0, 400.0);
        const int num = std::max (1, numerator.load()), den = std::max (1, denominator.load());
        const double seconds = (double) samples / sr;
        const double ppq = seconds * tempo / 60.0;
        const double beatsPerBar = num * 4.0 / den;
        info.setBpm (tempo);
        info.setTimeSignature (juce::AudioPlayHead::TimeSignature { num, den });
        info.setTimeInSamples (samples);
        info.setTimeInSeconds (seconds);
        info.setPpqPosition (ppq);
        info.setPpqPositionOfLastBarStart (std::floor (ppq / beatsPerBar) * beatsPerBar);
        info.setBarCount ((int64_t) std::floor (ppq / beatsPerBar));
        info.setIsPlaying (st != nullptr && st->load() != 0);
        info.setIsRecording (st != nullptr && st->load() == 2);
        info.setIsLooping (false);
        return info;
    }
};

// a control a unit shows on its settings window and its rack faceplate
struct UnitParam
{
    juce::String key, label;                 // key: saved in sessions, never change it
    std::atomic<float>* value;
    float lo, hi, def, mid = 0.0f;           // mid > lo: the knob's centre sits there (frequency knobs)
    std::function<juce::String (double)> text;
    bool isSwitch = false;                   // 0 / 1, shown as a button
};

namespace unittext
{
    inline juce::String db (double v)  { return (v > 0 ? "+" : "") + juce::String (v, 1) + " dB"; }
    inline juce::String pct (double v) { return juce::String ((int) std::round (v * 100)) + "% wet"; }
    inline juce::String hz (double v)  { return v >= 1000 ? juce::String (v / 1000, 2) + " kHz" : juce::String ((int) std::round (v)) + " Hz"; }
    inline juce::String ms (double v)  { return juce::String (v, 2) + " ms"; }
}

struct InsertUnit
{
    virtual ~InsertUnit() = default;
    virtual std::vector<UnitParam> params() { return {}; }      // VST3 plugins have their own editor instead
    virtual juce::String kind() const = 0;
    virtual juce::String name() const = 0;
    virtual void prepare (double sampleRate, int maxBlock) = 0;   // message thread, audio not using this unit
    virtual void process (float* l, float* r, int n) = 0;        // audio thread
    virtual int latency() const { return 0; }
    virtual juce::File file() const { return {}; }
    // a unit with a window of its own (TheDynamo): the editor, and the few controls the rack's faceplate shows
    virtual bool hasOwnEditor() const { return false; }
    virtual std::unique_ptr<juce::Component> createEditor() { return nullptr; }
    virtual std::vector<UnitParam> panelParams() { return params(); }
    // a unit whose detector can listen to the rack's key input (sidechain) instead of its own signal
    virtual bool takesKey() const { return false; }
    // audio thread: the rack's key for this block (a bus, lined up with the track), or nullptr when nothing keys it
    const float* keyL = nullptr;
    const float* keyR = nullptr;

    // one of ours put in for a plugin that was missing (MissingPlugins.h): the original, as the session saved it, so it
    // can go back once that plugin is installed (message thread)
    std::shared_ptr<const juce::XmlElement> standInFor;

    std::atomic<bool> bypassed { false };
    std::atomic<float> inDb { 0.0f }, outDb { 0.0f }, mix { 1.0f };   // what each kind uses is listed in its settings

    // Auto gain (the switch on the unit's window): the unit's output is brought back to the loudness of its input,
    // so a plugin that adds or takes away level doesn't upset the gain staging, and Bypass compares like for like.
    // Both sides are measured as a slow RMS (about 1.5 s); the correction moves smoothly, stays within +/- 18 dB, and
    // holds still through silence (below -60 dBFS) so a fade or a gap doesn't swing it.
    std::atomic<bool> autoGain { false };
    std::atomic<float> autoGainDb { 0.0f };   // the correction now, for the window's readout

    // the rack calls this instead of process(): the unit, then its auto gain
    void run (float* l, float* r, int n, double sampleRate)
    {
        if (! autoGain.load())
        {
            process (l, r, n);
            agGain = 1.0f; agIn = agOut = 0.0; autoGainDb = 0.0f;
            return;
        }
        auto power = [] (const float* a, const float* b, int m) { double e = 0; for (int i = 0; i < m; ++i) e += (double) a[i] * a[i] + (double) b[i] * b[i]; return e / (2.0 * std::max (1, m)); };
        const double before = power (l, r, n);
        process (l, r, n);
        const double after = power (l, r, n);
        const double k = 1.0 - std::exp (-(double) n / (1.5 * sampleRate));
        constexpr double kQuiet = 1.0e-6;   // -60 dBFS
        if (before > kQuiet)
        {
            agIn += (before - agIn) * k;
            agOut += (after - agOut) * k;
        }
        float target = agGain;
        if (agIn > kQuiet && agOut > 1.0e-12)
            target = (float) std::clamp (std::sqrt (agIn / agOut), 0.125, 8.0);   // +/- 18 dB
        const float step = (target - agGain) / (float) std::max (1, n);
        for (int i = 0; i < n; ++i) { agGain += step; l[i] *= agGain; r[i] *= agGain; }
        agGain = target;
        autoGainDb = 20.0f * std::log10 (std::max (1.0e-6f, agGain));
    }

private:
    float agGain = 1.0f;
    double agIn = 0.0, agOut = 0.0;
};

// ---------------------------------------------------------------------------------------------------------------- VST3
struct Vst3Unit final : InsertUnit
{
    // d: the description the plugin was created from (it names the plugin's file as the host found it, which is
    // what a session needs to load it again)
    explicit Vst3Unit (std::unique_ptr<juce::AudioPluginInstance> p, const juce::PluginDescription* d = nullptr) : plugin (std::move (p))
    {
        desc = d != nullptr ? *d : plugin->getPluginDescription();
        crashlog::step (plugin->getName() + ": setting the play head and buses");
        plugin->setPlayHead (&HostPlayHead::get());
        // ask for stereo in and out on the main buses; a plugin that refuses keeps its own layout
        juce::AudioProcessor::BusesLayout st;
        if (plugin->getBusCount (true) > 0) st.inputBuses.add (juce::AudioChannelSet::stereo());
        st.outputBuses.add (juce::AudioChannelSet::stereo());
        for (int b = 1; b < plugin->getBusCount (true); ++b)  st.inputBuses.add (juce::AudioChannelSet::disabled());
        for (int b = 1; b < plugin->getBusCount (false); ++b) st.outputBuses.add (juce::AudioChannelSet::disabled());
        // a plugin with a second input (its sidechain) gets it, stereo or mono, so the rack's key can reach it
        bool keyed = false;
        if (plugin->getBusCount (true) > 1)
            for (auto set : { juce::AudioChannelSet::stereo(), juce::AudioChannelSet::mono() })
            {
                auto withKey = st;
                withKey.inputBuses.getReference (1) = set;
                if (plugin->setBusesLayout (withKey)) { keyed = true; break; }
            }
        if (! keyed) plugin->setBusesLayout (st);
    }
    bool takesKey() const override { return plugin->getBusCount (true) > 1 && plugin->getChannelCountOfBus (true, 1) > 0; }
    ~Vst3Unit() override { plugin->releaseResources(); }

    // Every output of a multi-out instrument (a drum sampler's kick, snare, toms... outs), for rendering them to
    // tracks: on turns on all its output buses, off goes back to the main stereo pair. Message thread, with the plugin
    // not playing; prepare() again afterwards. Returns the number of output channels.
    int setAllOutputs (bool on)
    {
        plugin->releaseResources();
        juce::AudioProcessor::BusesLayout l = plugin->getBusesLayout();
        for (int b = 1; b < plugin->getBusCount (false); ++b)
        {
            auto* bus = plugin->getBus (false, b);
            auto set = on ? bus->getDefaultLayout() : juce::AudioChannelSet::disabled();
            if (on && set.isDisabled()) set = juce::AudioChannelSet::stereo();
            l.outputBuses.getReference (b) = set;
        }
        if (! plugin->setBusesLayout (l) && on)
            plugin->enableAllBuses();
        return plugin->getTotalNumOutputChannels();
    }
    // the outputs as they stand: each bus's name and its channels' place among all the output channels
    struct Output { juce::String name; int bus = 0, first = 0, channels = 0; };
    std::vector<Output> outputs() const
    {
        std::vector<Output> v;
        int ch = 0;
        for (int b = 0; b < plugin->getBusCount (false); ++b)
        {
            auto* bus = plugin->getBus (false, b);
            const int n = bus->getNumberOfChannels();
            if (n > 0) v.push_back ({ busName (b), b, ch, n });
            ch += n;
        }
        return v;
    }
    // what the outputs would be with all of them on (for choosing before a render, without touching the plugin)
    std::vector<Output> possibleOutputs() const
    {
        std::vector<Output> v;
        int ch = 0;
        for (int b = 0; b < plugin->getBusCount (false); ++b)
        {
            auto* bus = plugin->getBus (false, b);
            int n = b == 0 ? bus->getNumberOfChannels() : bus->getDefaultLayout().size();
            if (n <= 0) n = 2;
            v.push_back ({ busName (b), b, ch, n });
            ch += n;
        }
        return v;
    }
    juce::String busName (int b) const
    {
        auto* bus = plugin->getBus (false, b);
        const auto n = bus != nullptr ? bus->getName() : juce::String();
        return n.isNotEmpty() ? n : (b == 0 ? juce::String ("Main") : "Out " + juce::String (b + 1));
    }
    // render passes: every output channel of the last block lands here (sized by the caller before the pass)
    std::atomic<juce::AudioBuffer<float>*> capture { nullptr };

    juce::String kind() const override { return "VST3"; }
    juce::String name() const override { return plugin->getName(); }

    void prepare (double sr, int block) override
    {
        crashlog::step (name() + ": preparing to play (" + juce::String (sr) + " Hz, " + juce::String (block) + " samples)");
        plugin->releaseResources();
        plugin->setRateAndBufferSizeDetails (sr, block);
        plugin->prepareToPlay (sr, block);
        channels = std::max (2, std::max (plugin->getTotalNumInputChannels(), plugin->getTotalNumOutputChannels()));
        keyFirst = plugin->getBusCount (true) > 0 ? plugin->getChannelCountOfBus (true, 0) : 0;
        keyCount = plugin->getBusCount (true) > 1 ? plugin->getChannelCountOfBus (true, 1) : 0;
        scratch.setSize (channels, block, false, true, false);
        lat.store (plugin->getLatencySamples());
        crashlog::step (name() + ": first audio block (" + juce::String (plugin->getTotalNumInputChannels()) + " in, "
                        + juce::String (plugin->getTotalNumOutputChannels()) + " out)");
        firstBlock = true;
    }

    void process (float* l, float* r, int n) override
    {
        midi.clear();
        process (l, r, n, midi);
    }

    // instruments: notes in, audio out (l and r are replaced)
    void process (float* l, float* r, int n, juce::MidiBuffer& events)
    {
        if (n > scratch.getNumSamples()) return;
        scratch.clear (0, n);
        scratch.copyFrom (0, 0, l, n);
        scratch.copyFrom (1, 0, r, n);
        if (keyL != nullptr && keyCount > 0 && keyFirst + keyCount <= channels)
        {
            if (keyCount == 1) { scratch.copyFrom (keyFirst, 0, keyL, n, 0.5f); scratch.addFrom (keyFirst, 0, keyR, n, 0.5f); }
            else { scratch.copyFrom (keyFirst, 0, keyL, n); scratch.copyFrom (keyFirst + 1, 0, keyR, n); }
        }
        juce::AudioBuffer<float> view (scratch.getArrayOfWritePointers(), channels, n);
        plugin->processBlock (view, events);
        if (firstBlock) { firstBlock = false; crashlogPassedFirstBlock(); }
        if (auto* cap = capture.load())
            for (int c = 0; c < std::min (cap->getNumChannels(), plugin->getTotalNumOutputChannels()); ++c)
                if (n <= cap->getNumSamples()) cap->copyFrom (c, 0, view, c, 0, n);
        std::memcpy (l, view.getReadPointer (0), sizeof (float) * (size_t) n);
        std::memcpy (r, view.getReadPointer (plugin->getTotalNumOutputChannels() > 1 ? 1 : 0), sizeof (float) * (size_t) n);
    }

    // the latency the graph compensates: what the plugin reports, unless a measurement corrected it (Latency.h)
    int latency() const override { const int f = latencyFix.load(); return f >= 0 ? f : lat.load(); }
    int reportedLatency() const { return plugin->getLatencySamples(); }
    std::atomic<int> latencyFix { -1 };   // samples; -1 = trust the plugin

    // a plugin with no audio input that takes notes: it belongs on an instrument track, not in an insert slot
    bool isInstrument() const { return desc.isInstrument || plugin->getPluginDescription().isInstrument || (plugin->getTotalNumInputChannels() == 0 && plugin->acceptsMidi()); }

    std::unique_ptr<juce::AudioPluginInstance> plugin;
    juce::PluginDescription desc;

private:
    juce::AudioBuffer<float> scratch;
    juce::MidiBuffer midi;
    int channels = 2, keyFirst = 0, keyCount = 0;
    std::atomic<int> lat { 0 };
    std::atomic<bool> firstBlock { false };
    void crashlogPassedFirstBlock() { std::strcat (crashlog::stepText, ": passed"); }   // audio thread, once
};

// ----------------------------------------------------------------------------------------------------------------- NAM
// Its panel is NAM Input's, from The Workshop (nam/NamFace.h): input and output with meters, and a Baxandall EQ (bass,
// middle, treble) before the amp, after it, or both, each place with its own knobs. Knobs at 0 leave the sound untouched.
// Another capture can be loaded from the panel: the settings stay, and the audio thread takes it over between blocks.
struct NamUnit final : InsertUnit
{
    NamUnit (std::unique_ptr<nam::DSP> m, juce::File f) : source (std::move (f)) { captures.publish (std::make_shared<Capture> (std::move (m))); }

    // reads a .nam file; nullptr and why not if it can't
    static std::unique_ptr<nam::DSP> open (const juce::File& f, juce::String& err)
    {
        try
        {
           #if JUCE_WINDOWS
            auto m = nam::get_dsp (std::filesystem::path (f.getFullPathName().toWideCharPointer()));
           #else
            auto m = nam::get_dsp (std::filesystem::path (f.getFullPathName().toStdString()));
           #endif
            if (m == nullptr) err = "could not load";
            return m;
        }
        catch (const std::exception& e) { err = e.what(); }
        return nullptr;
    }

    juce::String kind() const override { return "NAM"; }
    std::vector<UnitParam> params() override
    {
        std::vector<UnitParam> v = panelParams();
        const float most = (float) baxandall::kMaxDb;
        v.push_back ({ "eqplace", "EQ place", &place, 0, 3, NamControls::eqBoth, 0, {} });
        const char* keys[] = { "prebass", "premid", "pretreble", "postbass", "postmid", "posttreble" };
        const char* names[] = { "Before: Bass", "Before: Middle", "Before: Treble", "After: Bass", "After: Middle", "After: Treble" };
        for (size_t i = 0; i < tone.size(); ++i) v.push_back ({ keys[i], names[i], &tone[i], -most, most, 0, 0, unittext::db });
        return v;
    }
    std::vector<UnitParam> panelParams() override   // the rack's faceplate
    {
        return { { "in", "Input", &inDb, -24, 24, 0, 0, unittext::db }, { "out", "Output", &outDb, -24, 24, 0, 0, unittext::db } };
    }
    juce::String name() const override { return source.getFileNameWithoutExtension(); }
    juce::File file() const override { return source; }
    bool hasOwnEditor() const override { return true; }
    std::unique_ptr<juce::Component> createEditor() override { return std::make_unique<Editor> (*this); }

    double trainedRate() const { return captures.published()->model->GetExpectedSampleRate(); }
    bool isResampling() const { return captures.published()->bridged; }

    // message thread: another capture in this one's place, with the same settings. Empty, or why not.
    juce::String load (const juce::File& f)
    {
        juce::String err;
        auto m = open (f, err);
        if (m == nullptr) return f.getFileName() + ": " + err;
        auto c = std::make_shared<Capture> (std::move (m));
        c->prepare (rate, block);
        source = f;
        lat.store (c->latency());
        captures.publish (std::move (c));
        if (onLoaded) onLoaded();
        return {};
    }
    void collect() { captures.collect(); }
    std::function<void()> onLoaded;   // the host: the name and maybe the latency are new

    void prepare (double sr, int maxBlock) override
    {
        rate = sr; block = maxBlock;
        captures.collect();
        captures.published()->prepare (sr, maxBlock);
        mono.assign ((size_t) maxBlock, 0.0f);
        wet.assign ((size_t) maxBlock, 0.0f);
        lat.store (captures.published()->latency());
        preEq.prepare (sr, settings (0, NamControls::eqBefore));
        postEq.prepare (sr, settings (3, NamControls::eqAfter));
    }

    void process (float* l, float* r, int n) override
    {
        auto* c = captures.current();
        if (c == nullptr || (size_t) n > mono.size()) return;
        const float gi = mdaw::dbToGain (inDb.load()), go = mdaw::dbToGain (outDb.load()) * c->normalise;
        for (int i = 0; i < n; ++i) mono[(size_t) i] = 0.5f * (l[i] + r[i]) * gi;
        equalise (preEq, settings (0, NamControls::eqBefore), mono.data(), n);
        loudest (inPeak, mono.data(), n);

        float* y = mono.data();
        if (c->bridged) c->bridge.process (y, n, c->run);
        else
        {
            float* ins[1] = { mono.data() };
            float* outs[1] = { wet.data() };
            c->model->process (ins, outs, n);
            y = wet.data();
        }
        equalise (postEq, settings (3, NamControls::eqAfter), y, n);
        for (int i = 0; i < n; ++i) l[i] = r[i] = y[i] * go;
        loudest (outPeak, l, n);
    }

    int latency() const override { return lat.load(); }

    std::atomic<float> place { (float) NamControls::eqBoth };                  // NamControls::EqPlace
    std::array<std::atomic<float>, 6> tone {};                                 // before: bass, middle, treble; after: the same
    std::atomic<bool> levelsFolded { false }, eqFolded { false };              // the panel's sections
    std::atomic<float> inPeak { 0.0f }, outPeak { 0.0f };                      // for the panel's meters

private:
    // A capture and what it needs to run. It runs at the rate it was trained at (usually 48 kHz). At any other session rate it
    // is resampled in and out (Resampler.h), which adds a few dozen samples of latency that the graph compensates.
    struct Capture
    {
        explicit Capture (std::unique_ptr<nam::DSP> m) : model (std::move (m))
        {
            // captures are levelled to -18 dB so swapping models does not jump in volume
            if (model->HasLoudness()) normalise = mdaw::dbToGain (-18.0f - (float) model->GetLoudness());
        }
        void prepare (double sr, int maxBlock)
        {
            const double trained = model->GetExpectedSampleRate();
            bridged = trained > 0 && std::abs (trained - sr) > 1.0;
            int inner = maxBlock;
            if (bridged)
            {
                bridge.init (sr, trained, maxBlock);
                inner = bridge.innerMaxBlock();
                run = [this] (float* in, float* out, int n) { float* i[1] = { in }; float* o[1] = { out }; model->process (i, o, n); };
            }
            model->Reset (bridged ? trained : sr, inner);
        }
        int latency() const { return bridged ? bridge.latency() : 0; }

        std::unique_ptr<nam::DSP> model;
        float normalise = 1.0f;
        bool bridged = false;
        mdaw::RateBridge bridge;
        mdaw::RateBridge::Process run;
    };

    struct Editor final : juce::Component, NamControls
    {
        explicit Editor (NamUnit& u) : unit (u)
        {
            face = std::make_unique<NamFace> (*this, 0.9f);   // it sizes itself, and this follows
            addAndMakeVisible (*face);
            setSize (face->getWidth(), face->getHeight());
        }
        void childBoundsChanged (juce::Component* c) override { if (c == face.get()) setSize (c->getWidth(), c->getHeight()); }

        std::atomic<float>* value (int id) const
        {
            if (id == inGain) return &unit.inDb;
            if (id == outGain) return &unit.outDb;
            if (id == NamControls::place) return &unit.place;
            return id >= preBass && id <= postTreble ? &unit.tone[(size_t) (id - preBass)] : nullptr;
        }
        float get (int id) const override
        {
            if (id == NamControls::levelsFolded) return unit.levelsFolded.load() ? 1.0f : 0.0f;
            if (id == NamControls::eqFolded) return unit.eqFolded.load() ? 1.0f : 0.0f;
            auto* v = value (id);
            return v != nullptr ? v->load() : 0.0f;
        }
        void set (int id, float x) override
        {
            if (id == NamControls::levelsFolded) unit.levelsFolded = x > 0.5f;
            else if (id == NamControls::eqFolded) unit.eqFolded = x > 0.5f;
            else if (auto* v = value (id)) *v = x;
        }
        juce::String captureName() const override { return unit.name(); }
        juce::String problem() const override { return failed; }
        juce::String hint() const override { return "The capture is brought to its usual level. Auto gain, above, matches it to the bypassed sound."; }
        void choose() override
        {
            chooser = std::make_unique<juce::FileChooser> ("Choose a NAM capture", unit.file().getParentDirectory(), "*.nam");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                  [this] (const juce::FileChooser& fc) { if (fc.getResult().existsAsFile()) load (fc.getResult()); });
        }
        void load (const juce::File& f) override { failed = unit.load (f); face->refresh(); }
        float takeInPeak() override { unit.collect(); return unit.inPeak.exchange (0.0f); }
        float takeOutPeak() override { return unit.outPeak.exchange (0.0f); }

        NamUnit& unit;
        juce::String failed;
        std::unique_ptr<NamFace> face;
        std::unique_ptr<juce::FileChooser> chooser;
    };

    baxandall::Settings settings (size_t first, int where) const
    {
        if (((int) place.load() & where) == 0) return {};
        return { tone[first].load(), tone[first + 1].load(), tone[first + 2].load() };
    }
    static void equalise (baxandall::ToneControl& eq, const baxandall::Settings& to, float* x, int n)
    {
        eq.setTarget (to);
        if (eq.isIdle()) return;
        constexpr int kGlide = 16;   // the knobs move in steps of this many samples
        float none = 0.0f;           // the EQ is stereo, the amp is mono
        for (int i = 0; i < n; ++i)
        {
            if ((i % kGlide) == 0) eq.glide (std::min (kGlide, n - i));
            eq.process (x[i], none);
        }
    }
    static void loudest (std::atomic<float>& peak, const float* x, int n)
    {
        float p = 0.0f;
        for (int i = 0; i < n; ++i) p = std::max (p, std::abs (x[i]));
        if (p > peak.load()) peak = p;
    }

    mdaw::Handoff<Capture> captures;
    juce::File source;
    double rate = 48000.0;
    int block = mdaw::kMaxBlock;
    std::vector<float> mono, wet;
    baxandall::ToneControl preEq, postEq;
    std::atomic<int> lat { 0 };
};

// ------------------------------------------------------------------------------------------------------------------ IR
// A plugin a session uses that is not on this computer (or would not start): it keeps the session's copy of the
// plugin's name and settings, so saving again loses nothing, and passes the sound through untouched until the plugin is
// installed and the session opened again (Umberto, December 26). knobs: the plugin's controls as they read when it was
// last saved (name and shown value), which a stand-in of ours takes its settings from.
struct MissingUnit final : InsertUnit
{
    explicit MissingUnit (const juce::XmlElement& x) : saved (std::make_unique<juce::XmlElement> (x))
    {
        if (auto* p = x.getChildByName ("PLUGIN"))
        {
            plugName = p->getStringAttribute ("name");
            maker = p->getStringAttribute ("manufacturer");
            category = p->getStringAttribute ("category");
        }
        if (plugName.isEmpty()) plugName = "a plugin";
    }
    std::unique_ptr<juce::XmlElement> saved;
    juce::String plugName, maker, category;
    juce::String kind() const override { return "Missing"; }
    juce::String name() const override { return plugName + " (not installed)"; }
    void prepare (double, int) override {}
    void process (float*, float*, int) override {}
};

struct IrUnit final : InsertUnit
{
    bool loaded = false;
    explicit IrUnit (juce::File f) : source (std::move (f)) {}

    juce::String kind() const override { return "IR"; }
    std::vector<UnitParam> params() override
    {
        return { { "mix", "Mix", &mix, 0, 1, 1, 0, unittext::pct }, { "out", "Output", &outDb, -24, 24, 0, 0, unittext::db } };
    }
    juce::String name() const override { return source.getFileNameWithoutExtension(); }
    juce::File file() const override { return source; }

    void prepare (double sr, int block) override
    {
        // the IR keeps its own level (cabinet IRs are usually levelled already); the Output knob trims it.
        // Loaded before the first prepare, it is ready at once (prepare builds it) instead of fading in on a background
        // thread a few blocks later; later prepares rebuild it from the copy the convolution keeps.
        if (! loaded)
        {
            conv.loadImpulseResponse (source, juce::dsp::Convolution::Stereo::yes, juce::dsp::Convolution::Trim::yes, 0,
                                      juce::dsp::Convolution::Normalise::no);
            loaded = true;
        }
        conv.prepare ({ sr, (juce::uint32) block, 2 });
        conv.reset();
        dry.setSize (2, block, false, true, false);
    }

    void process (float* l, float* r, int n) override
    {
        if (n > dry.getNumSamples()) return;
        const float m = std::clamp (mix.load(), 0.0f, 1.0f), go = mdaw::dbToGain (outDb.load());
        dry.copyFrom (0, 0, l, n); dry.copyFrom (1, 0, r, n);
        float* ch[2] = { l, r };
        juce::dsp::AudioBlock<float> block (ch, 2, (size_t) n);
        conv.process (juce::dsp::ProcessContextReplacing<float> (block));
        for (int i = 0; i < n; ++i)
        {
            l[i] = (l[i] * m + dry.getSample (0, i) * (1.0f - m)) * go;
            r[i] = (r[i] * m + dry.getSample (1, i) * (1.0f - m)) * go;
        }
    }

    int latency() const override { return conv.getLatency(); }

private:
    juce::File source;
    juce::dsp::Convolution conv;
    juce::AudioBuffer<float> dry;
};

// ------------------------------------------------------------------------------------------------------------ the rack
class InsertRack final : public mdaw::Processor
{
public:
    static constexpr int kSlots = 2;
    using Units = std::array<std::shared_ptr<InsertUnit>, kSlots>;

    InsertRack() { slots.publish (std::make_shared<Units>()); }

    // message thread
    const Units& units() const { return *slots.published(); }

    void set (int slot, std::shared_ptr<InsertUnit> u)
    {
        if (slot < 0 || slot >= kSlots) return;
        if (u != nullptr) u->prepare (sr, block);
        auto next = std::make_shared<Units> (units());
        (*next)[(size_t) slot] = std::move (u);
        slots.publish (next);
    }

    void collect() { slots.collect(); }
    double sampleRate() const { return sr; }
    int blockSize() const { return block; }

    int latencySamples() const override
    {
        int total = 0;
        for (auto& u : units()) if (u != nullptr && ! u->bypassed.load()) total += u->latency();
        return total;
    }

    void prepare (double sampleRate, int maxBlock) override
    {
        sr = sampleRate; block = maxBlock;
        for (auto& u : units()) if (u != nullptr) u->prepare (sr, block);
    }

    // port 0: the signal; port 1: the key (sidechain), a bus the console wires in (Console::setKey). The engine lines
    // the two up, so plugin delay on either path never puts the key early or late.
    int numInputs() const override { return 2; }

    void process (const mdaw::StereoBuf* in, mdaw::StereoBuf* out, int n) override
    {
        std::memcpy (out[0].l, in[0].l, sizeof (float) * (size_t) n);
        std::memcpy (out[0].r, in[0].r, sizeof (float) * (size_t) n);
        const bool keyed = keyBus.load() >= 0;
        if (auto* u = slots.current())
            for (auto& unit : *u)
                if (unit != nullptr && ! unit->bypassed.load())
                {
                    unit->keyL = keyed ? in[1].l : nullptr;
                    unit->keyR = keyed ? in[1].r : nullptr;
                    unit->run (out[0].l, out[0].r, n, sr);
                }
        if (keyed && keyListen.load())   // Key listen: hear what the detectors hear
        {
            std::memcpy (out[0].l, in[1].l, sizeof (float) * (size_t) n);
            std::memcpy (out[0].r, in[1].r, sizeof (float) * (size_t) n);
        }
    }

    // the bus that keys this rack (-1: none). Set it through Console::setKey, which wires the bus in.
    std::atomic<int> keyBus { -1 };
    std::atomic<bool> keyListen { false };   // not saved: a monitoring aid
    bool takesKey() const
    {
        for (auto& u : units()) if (u != nullptr && u->takesKey()) return true;
        return false;
    }

    bool empty() const
    {
        for (auto& u : units()) if (u != nullptr) return false;
        return true;
    }

private:
    mdaw::Handoff<Units> slots;
    double sr = 48000.0;
    int block = mdaw::kMaxBlock;
};
