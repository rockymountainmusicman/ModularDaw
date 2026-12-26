// TheUmbrella: the checks, the plugin chain, the interface pass, the saved capture and the score.
// The test signal is NAM's own and isn't in this repository, so the checks run on a stand-in with the same layout. With
// the real file (MDAW_TEST_SIGNAL=path) and a capture made from a known circuit, its fingerprint is checked too.
#include <JuceHeader.h>
#include "app/StripView.h"
#include "app/InsertHost.h"
#include "app/UmbrellaView.h"

#include <cstdio>

static int failures = 0;
static void check (bool ok, const juce::String& what) { std::printf ("%s  %s\n", ok ? "PASS" : "FAIL", what.toRawUTF8()); std::fflush (stdout); if (! ok) ++failures; }

using namespace umbrella;

// the layout of NAM's signal: 9 s of playing (quiet by 7.75 s), silence, blips, chirps, noise, playing, silence, the
// first 9 s again. Playing: plucked notes with harmonics.
static Mono standIn()
{
    Mono v ((size_t) kSignalLength, 0.0f);
    juce::Random rng (7);
    auto notes = [&] (double from, double to)
    {
        for (double t = from; t < to; t += 0.35)
        {
            const double f = 82.4 * std::pow (2.0, rng.nextInt (30) / 12.0), g = 0.1 + 0.4 * rng.nextDouble();
            const size_t a = at (t), b = std::min (at (to), at (t + 1.2));
            for (size_t i = a; i < b; ++i)
            {
                const double s = (double) (i - a) / kRate;
                double x = 0;
                for (int h = 1; h < 9; ++h) x += std::sin (juce::MathConstants<double>::twoPi * f * h * s) * std::exp (-s * (2.0 + h)) / h;
                v[i] += (float) (0.5 * g * x);
            }
        }
    };
    notes (0.2, 7.7);
    v[at (10.5)] = v[at (11.5)] = 0.99f;
    double ph = 0;
    for (size_t i = at (12); i < at (15); ++i) { const double t = (double) (i - at (12)) / (3 * kRate); ph += juce::MathConstants<double>::twoPi * 20.0 * std::pow (1000.0, t) / kRate; v[i] = 0.5f * (float) std::sin (ph); }
    for (size_t i = at (15); i < at (17); ++i) v[i] = 0.2f * (float) (rng.nextDouble() * 2 - 1);
    notes (17, 180);
    std::copy (v.begin(), v.begin() + (long) at (9), v.begin() + (long) at (181));
    return v;
}

// an amp of sorts: a high pass, a soft clip, a low pass, then so many samples late
static Mono amp (const Mono& x, int delay, float drive = 6.0f, float level = 0.4f, float hiss = 1.0e-4f)
{
    Mono y (x.size() + at (1.5), 0.0f);
    juce::Random rng (3);
    float hp = 0, prev = 0, lp = 0;
    for (size_t i = 0; i < y.size(); ++i)
    {
        const float s = i >= (size_t) delay && i - (size_t) delay < x.size() ? x[i - (size_t) delay] : 0.0f;
        hp = 0.99f * (hp + s - prev); prev = s;
        lp += 0.45f * (std::tanh (drive * hp) - lp);
        y[i] = level * lp + hiss * (rng.nextFloat() * 2 - 1);
    }
    return y;
}

static juce::String say (const Report& r) { juce::StringArray v; for (auto& c : r.checks) v.add (c.name + " " + c.value); return v.joinIntoString (", "); }
static bool problem (const Report& r, const char* n) { auto* c = r.find (n); return c != nullptr && c->state == Check::problem; }

// ---- the panel, used as a person would, with an interface that isn't there ----
// the pretend interface: 4 outs, 4 ins, an amp on a cable from output 3 to input 1, 600 samples round trip. Input 2 is a
// mic 23 samples further away, input 3 a dark one 62 further and upside down, input 4 a thin one 9 further. It runs
// many times faster than real time
struct PretendDevice final : juce::AudioIODevice, juce::Thread
{
    PretendDevice() : AudioIODevice ("Pretend interface", "Pretend"), Thread ("pretend") {}
    ~PretendDevice() override { close(); }
    juce::StringArray getOutputChannelNames() override { return { "Out 1", "Out 2", "Out 3", "Out 4" }; }
    juce::StringArray getInputChannelNames() override { return { "In 1", "In 2", "In 3", "In 4" }; }
    juce::Array<double> getAvailableSampleRates() override { return { 44100.0, 48000.0 }; }
    juce::Array<int> getAvailableBufferSizes() override { return { 256 }; }
    int getDefaultBufferSize() override { return 256; }
    juce::String open (const juce::BigInteger&, const juce::BigInteger&, double r, int) override { rate = r > 0 ? r : 48000.0; opened = true; return {}; }
    void close() override { stop(); opened = false; }
    bool isOpen() override { return opened; }
    void start (juce::AudioIODeviceCallback* c) override { stop(); cb = c; c->audioDeviceAboutToStart (this); startThread(); }
    void stop() override { stopThread (2000); if (cb != nullptr) { cb->audioDeviceStopped(); cb = nullptr; } }
    bool isPlaying() override { return isThreadRunning(); }
    juce::String getLastError() override { return {}; }
    int getCurrentBufferSizeSamples() override { return 256; }
    double getCurrentSampleRate() override { return rate; }
    int getCurrentBitDepth() override { return 24; }
    juce::BigInteger getActiveOutputChannels() const override { return juce::BigInteger (15); }
    juce::BigInteger getActiveInputChannels() const override { return juce::BigInteger (15); }
    int getOutputLatencyInSamples() override { return 0; }
    int getInputLatencyInSamples() override { return 0; }
    int getXRunCount() const noexcept override { return 0; }
    void run() override
    {
        std::vector<std::vector<float>> o (4, std::vector<float> (256)), i (4, std::vector<float> (256));
        float* outs[] = { o[0].data(), o[1].data(), o[2].data(), o[3].data() };
        const float* ins[] = { i[0].data(), i[1].data(), i[2].data(), i[3].data() };
        std::vector<float> air (128, 0.0f); size_t w2 = 0; float dark = 0, thin = 0, was = 0;
        std::vector<float> cable (600 - 256, 0.0f); size_t w = 0; float lp = 0; juce::Random rng (5);
        for (int k = 0; ! threadShouldExit(); ++k)
        {
            cb->audioDeviceIOCallbackWithContext (ins, 4, outs, 4, 256, {});
            for (size_t s = 0; s < 256; ++s)
            {
                lp += 0.4f * (std::tanh (gain * o[2][s]) - lp);
                i[0][s] = cable[w]; cable[w] = 0.45f * lp + 1.0e-4f * (rng.nextFloat() * 2 - 1); w = (w + 1) % cable.size();
                air[w2] = i[0][s];
                auto far = [&] (size_t n) { return air[(w2 + air.size() - n) % air.size()]; };
                if (spots[0] >= 0)   // two of the same mic on a ring around it, the ones behind it upside down
                {
                    for (size_t m = 0; m < 2; ++m) { const auto at = (size_t) spots[m].load(); i[m][s] = (at >= 3 && at <= 5 ? -0.6f : 1.0f) * (1.0f - 0.07f * (float) m) * far (kRing[at]); }
                    w2 = (w2 + 1) % air.size();
                    continue;
                }
                i[1][s] = 0.8f * far (23);
                dark += 0.25f * (far (62) - dark); i[2][s] = -0.9f * dark;
                thin = 0.88f * (thin + far (9) - was); was = far (9); i[3][s] = thin;
                w2 = (w2 + 1) % air.size();
            }
            if (k % 10 == 0) wait (1);
        }
    }
    std::atomic<float> gain { 40.0f };
    double rate = 48000.0;
    static constexpr std::array<size_t, 8> kRing { 0, 14, 40, 75, 96, 70, 37, 12 };   // how much later each spot hears it
    std::array<std::atomic<int>, 2> spots { -1, -1 };
    juce::AudioIODeviceCallback* cb = nullptr;
    bool opened = false;
};
struct PretendType final : juce::AudioIODeviceType
{
    PretendType() : AudioIODeviceType ("Pretend") {}
    void scanForDevices() override {}
    juce::StringArray getDeviceNames (bool) const override { return { "Pretend interface" }; }
    int getDefaultDeviceIndex (bool) const override { return 0; }
    int getIndexOfDevice (juce::AudioIODevice* d, bool) const override { return d != nullptr ? 0 : -1; }
    bool hasSeparateInputsAndOutputs() const override { return false; }
    juce::AudioIODevice* createDevice (const juce::String&, const juce::String&) override { return new PretendDevice(); }
};
struct Router final : juce::AudioIODeviceCallback
{
    DevicePass io;
    void audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const* out, int numOut, int n, const juce::AudioIODeviceCallbackContext&) override
    {
        if (io.process (in, numIn, out, numOut, n)) return;
        for (int c = 0; c < numOut; ++c) std::memset (out[c], 0, sizeof (float) * (size_t) n);
    }
    void audioDeviceAboutToStart (juce::AudioIODevice*) override {}
    void audioDeviceStopped() override {}
};

static void runFor (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); }
static juce::TextButton* button (juce::Component& v, const juce::String& text)
{
    for (auto* c : v.getChildren()) if (auto* b = dynamic_cast<juce::TextButton*> (c); b != nullptr && b->isVisible() && b->isEnabled() && b->getButtonText() == text) return b;
    return nullptr;
}
static bool waitFor (juce::Component& v, const juce::String& text, double seconds)
{
    const auto end = juce::Time::getMillisecondCounterHiRes() + seconds * 1000;
    while (juce::Time::getMillisecondCounterHiRes() < end) { runFor (40); if (button (v, text) != nullptr) return true; }
    return false;
}
static bool press (juce::Component& v, const juce::String& text) { auto* b = button (v, text); if (b != nullptr) b->onClick(); return b != nullptr; }
static void picture (juce::Component& v, const juce::String& name)
{
    const auto dir = juce::SystemStats::getEnvironmentVariable ("MDAW_PICTURES", {});
    if (dir.isEmpty()) return;
    auto f = juce::File (dir).getChildFile (name + ".png"); f.deleteFile();
    juce::FileOutputStream o (f); juce::PNGImageFormat().writeImageToStream (v.createComponentSnapshot (v.getLocalBounds(), true, 1.5f), o);
}

// a miked amp that drives hard, through a cabinet that booms at 92 Hz, in a room; its delay never moves
static Mono boomyAmp (const Mono& x, float drive)
{
    const double w = juce::MathConstants<double>::twoPi * 92.0 / kRate, r = 0.9988;
    Mono dry (x.size() + at (1.5), 0.0f);
    double y1 = 0, y2 = 0, low = 0, high = 0;
    for (size_t i = 0; i < x.size(); ++i)
    {
        high += 0.02 * (x[i] - high);
        const double v = std::tanh (drive * (x[i] - high) + 0.2) - std::tanh (0.2);
        const double boom = 0.0009 * v + 2 * r * std::cos (w) * y1 - r * r * y2; y2 = y1; y1 = boom;
        low += 0.45 * (v + boom - low);
        dry[i + 1400] = (float) low;
    }
    Mono y = dry; juce::Random rng (3);
    for (int k = 0; k < 14; ++k) { const auto d = (size_t) (60 + rng.nextInt (1100)); const float g = 0.35f * (rng.nextFloat() * 2 - 1); for (size_t i = d; i < y.size(); ++i) y[i] += g * dry[i - d]; }
    const float top = peakOf (y);
    for (auto& v : y) v = 0.5f * v / top + 2e-4f * (rng.nextFloat() - 0.5f);
    return y;
}
static void boomyAmps (const Mono& x, const juce::String& what)
{
    for (float drive : { 0.5f, 60.0f, 600.0f })
    {
        const auto y = boomyAmp (x, drive);
        const auto r = analyse (x, y, From::outboard), daw = analyse (x, y, From::daw);
        check (! problem (r, "Delay") && ! problem (daw, "Delay") && r.repeat < 0.01 && std::abs (r.delay - 1400) < 100, what + ": a boomy amp in a room, driven " + juce::String (drive, 1) + ", is steady: " + say (r));
        if (drive != 60.0f) continue;
        auto d = y; d.erase (d.begin() + (long) at (100), d.begin() + (long) at (100) + 512);
        const auto lost = analyse (x, d, From::outboard);
        check (problem (lost, "Delay") && lost.find ("Delay")->text.contains ("512 samples"), "and a buffer lost from it is caught, to the sample");
        const auto drift = analyse (x, resample (y, 1.0e6, 1.0e6 + 20.0), From::outboard);
        check (problem (drift, "Delay"), "and so are two devices whose clocks differ");
    }
}

// needs NAM's own signal, so only with MDAW_TEST_SIGNAL; run it with HOME somewhere temporary
static void panel (const juce::File& signal, const juce::File& namFile)
{
    InsertHost host;
    juce::AudioDeviceManager devices;
    devices.addAudioDeviceType (std::make_unique<PretendType>());
    devices.setCurrentAudioDeviceType ("Pretend", true);
    devices.initialise (4, 4, nullptr, true, "Pretend interface");
    Router router;
    devices.addAudioCallback (&router);
    check (devices.getCurrentAudioDevice() != nullptr && TestSignal::adopt (signal), "the pretend interface is on and the signal is in place");
    {
        View v (host, devices, router.io);
        check (waitFor (v, "Check", 20), "outboard is ready to check");
        {
            auto find = [&v] (const char* t) -> juce::Button* { for (auto* c : v.getChildren()) if (auto* b = dynamic_cast<juce::Button*> (c); b != nullptr && b->getButtonText() == t) return b; return nullptr; };
            auto only = [&] (const char* on, std::initializer_list<const char*> off)   // as a click does
            {
                find (on)->setToggleState (true, juce::sendNotificationSync);
                bool ok = find (on)->getToggleState();
                for (auto* o : off) ok = ok && ! find (o)->getToggleState();
                check (ok, juce::String ("a click on ") + on + " leaves only that one lit");
            };
            only ("Plugin chain", { "Outboard" }); only ("Outboard", { "Plugin chain" });
            only ("Cabinet IR", { "NAM", "Reverb IR" }); only ("NAM", { "Cabinet IR", "Reverb IR" });
        }
        {
            // the interface at another rate: a NAM is warned about, an IR isn't, and nothing starts by itself
            auto at441 = [&] { auto s = devices.getAudioDeviceSetup(); s.sampleRate = 44100; devices.setAudioDeviceSetup (s, true); runFor (200); };
            at441();
            press (v, "Check"); runFor (300);
            check (! router.io.active() && button (v, "Go on anyway") != nullptr && devices.getCurrentAudioDevice()->getCurrentSampleRate() == 44100.0, "at 44.1 kHz it warns before a NAM's check, and doesn't start");
            picture (v, "1b not at 48 kHz");
            check (press (v, "Go on anyway"), "with a way to go on");
            check (waitFor (v, "Capture", 30), "it can go on at that rate, if asked to");
            press (v, "Check again"); check (waitFor (v, "Capture", 30), "and doesn't ask again");
            devices.setAudioDeviceSetup ([&] { auto s = devices.getAudioDeviceSetup(); s.sampleRate = 48000; return s; }(), true); runFor (200);
            check (waitFor (v, "Check", 5), "a new rate means a new check");
            at441();
            press (v, "Check"); check (press (v, "Set to 48 kHz") || button (v, "Go on anyway") != nullptr, "or to change it");
            if (devices.getCurrentAudioDevice()->getCurrentSampleRate() != 48000.0) v.setRate();   // built as Modular DAW, it leaves the rate to Settings
            check (devices.getCurrentAudioDevice()->getCurrentSampleRate() == 48000.0 && waitFor (v, "Check", 5) && ! router.io.active(), "or it sets the interface to 48 kHz, and waits for Check");
            auto* amp = dynamic_cast<PretendDevice*> (devices.getCurrentAudioDevice()); amp->gain = 1.5f;
            v.setMake (View::Make::cabinet); at441(); press (v, "Check");
            check (waitFor (v, "Capture", 30), "an IR's check just starts"); picture (v, "1c an IR at 44.1 kHz");
            if (auto* d = dynamic_cast<PretendDevice*> (devices.getCurrentAudioDevice())) d->gain = 40.0f;
            v.setMake (View::Make::nam);
            devices.setAudioDeviceSetup ([&] { auto s = devices.getAudioDeviceSetup(); s.sampleRate = 48000; return s; }(), true); runFor (200);
            waitFor (v, "Check", 5);
        }
        picture (v, "1 source");
        press (v, "Check");
        check (waitFor (v, "Capture", 30), "the check passes");
        picture (v, "2 checked");
        press (v, "Capture");
        runFor (450);
        picture (v, "3 capturing");
        check (waitFor (v, "Load the .nam", 90), "the capture is made and saved");
        picture (v, "4 train");
        const auto all = Package::all();
        check (all.size() == 1 && all[0].notebook().loadFileAsString().contains ("capture_name = \\\"" + all[0].name() + "\\\"") && ! juce::JSON::parse (all[0].notebook()).isVoid() && all[0].notes().loadFileAsString().contains ("\"delayRemoved\": 60"), "with its notebook, its notes and the delay taken out");
        // its details, filled in before training: kept with it, and in its notebook's form
        v.openDetails(); picture (v, "4a details");
        for (auto* c : v.getChildren()) if (auto* s = dynamic_cast<look::DetailsSheet*> (c); s != nullptr && s->isVisible())
        {
            auto d = s->details(); d.values = { all[0].name(), "Someone", "Fender", "Mustang \"III\"", "amp_cab", "clean" };
            s->open (d, "Save", ""); press (*s, "Save");
        }
        {
            const auto book = all[0].notebook().loadFileAsString();
            check (juce::JSON::parse (all[0].notes())["details"]["gear_model"] == "Mustang \"III\"" && ! juce::JSON::parse (book).isVoid() && book.contains ("gear_model = \\\"Mustang III\\\"") && book.contains ("gear_type = \\\"amp_cab\\\"") && book.contains ("modeled_by = \\\"Someone\\\""), "its details are kept with it, and in the notebook");
        }
        // the real trainer takes minutes, so only where one is given; two rounds of it
        if (Trainer::installed())
        {
            press (v, "Train on this computer..."); runFor (300);
            press (v, "Stop");
            check (waitFor (v, "Load the .nam", 20) && ! all[0].model().existsAsFile(), "training on this computer can be stopped");
            press (v, "Train on this computer...");
            check (waitFor (v, "Load the .nam", 200), "it times itself");
            picture (v, "4b how long");
            v.trainFor (2);
            runFor (3000); picture (v, "4c training");
            check (waitFor (v, "Play", 400) && all[0].model().existsAsFile(), "and trains the capture, which then plays");
            NamDetails d; juce::String score;
            check (NamDetails::read (all[0].model(), d, score) && d.values[2] == "Fender" && d.values[4] == "amp_cab" && score.contains ("added together"), "and the .nam says what was filled in");
            picture (v, "4d trained here");
        }
        press (v, "New capture");
        check (waitFor (v, "Check", 5), "and it is ready for another");
        if (auto* d = dynamic_cast<PretendDevice*> (devices.getCurrentAudioDevice())) d->gain = 0.0f;
        press (v, "Check");
        check (waitFor (v, "Check", 30) && Package::all().size() == 1, "with the cable out, nothing is captured");
        picture (v, "5 nothing back");

        v.setFrom (From::plugins);
        juce::XmlElement n ("Insert"); n.setAttribute ("kind", "NAM"); n.setAttribute ("file", namFile.getFullPathName());
        host.restoreUnit (v.pluginChain().rackOf (0), 0, n, {});
        runFor (300);
        check (button (v, "Check") == nullptr, "a plugin chain waits for the license box");
        for (auto* c : v.getChildren()) if (auto* t = dynamic_cast<juce::ToggleButton*> (c)) t->setToggleState (true, juce::sendNotificationSync);
        press (v, "Check");
        check (waitFor (v, "Capture", 60), "the chain checks out");
        picture (v, "6 chain");
        press (v, "Capture");
        check (waitFor (v, "Load the .nam", 200) && Package::all().size() == 2, "the chain is captured and saved");
        for (auto& p : Package::all()) if (p.notes().loadFileAsString().contains ("plugin chain")) namFile.copyFileTo (p.model());
    }
    if (auto* d = dynamic_cast<PretendDevice*> (devices.getCurrentAudioDevice())) d->gain = 40.0f;
    {
        // four mics on the amp
        View v (host, devices, router.io);
        waitFor (v, "Check", 20);
        const char* names[] { "SM57", "Twin", "Vin Vet", "TLM102" };
        for (int i = 0; i < 4; ++i) v.setMic (i, names[i], i);
        press (v, "Check");
        check (waitFor (v, "Capture", 30) && v.xray() != nullptr && v.xray()->size() == 4, "four mics are checked in one pass");
        if (auto* x = v.xray())
            check (std::abs (x->lateness (1) - 23) < 0.1 && std::abs (x->lateness (2) - 62) < 6 && x->fitOf (2).inverted && std::abs (x->lateness (3) - 9) < 6,
                   "and their distances are read: " + juce::String (x->lateness (1), 2) + ", " + juce::String (x->lateness (2), 2) + ", " + juce::String (x->lateness (3), 2));
        picture (v, "8 mics checked");
        press (v, "Capture");
        check (waitFor (v, "Save the mix", 90), "the four are captured and meet on the X-ray");
        picture (v, "9 x-ray");
        for (auto* c : v.getChildren()) if (auto* p = dynamic_cast<look::Plate*> (c))
        {
            p->before.setToggleState (true, juce::dontSendNotification); p->before.onClick(); runFor (50);
            picture (v, "10 as recorded");
            p->after.setToggleState (true, juce::dontSendNotification); p->after.onClick();
            p->listen.onClick(); runFor (2500);
            check (router.io.active(), "the mix can be heard");
            const auto was = p->trimmed();
            p->trim.setToggleState (false, juce::dontSendNotification); p->trim.onClick(); runFor (1500);
            check (router.io.active() && *std::min_element (was.begin(), was.end()) < -0.05f && *std::min_element (p->trimmed().begin(), p->trimmed().end()) == 0.0f, "the overlap is trimmed by up to " + juce::String (-*std::min_element (was.begin(), was.end()), 1) + " dB, and that can be switched off while it plays");
            picture (v, "10b not trimmed");
            p->trim.setToggleState (true, juce::dontSendNotification); p->trim.onClick();
            p->listen.onClick(); runFor (100);
            check (! router.io.active(), "and stopped");
        }
        const auto before = Package::all().size();
        press (v, "Save the mix");
        check (waitFor (v, "Load the .nam", 90) && Package::all().size() == before + 1 && Package::all()[0].mics().size() == 4, "the mix and its four mics are saved");
        picture (v, "11 mix saved");
        press (v, "New capture");
        waitFor (v, "Check", 5);
        // earlier captures, and a .nam, over each other
        v.addNam (namFile);
        check (waitFor (v, "Add a layer...", 90) && v.xray() != nullptr && v.xray()->size() == 1, "a .nam goes on the X-ray");
        v.addRecording ("Four mics", Package::all()[0].recording());
        check (waitFor (v, "Save the mix", 30) && v.xray()->size() == 2, "and an earlier capture over it");
        picture (v, "12 captures");
    }
    {
        // two of the same mic, moved round the amp in four passes
        auto* d = dynamic_cast<PretendDevice*> (devices.getCurrentAudioDevice());
        View v (host, devices, router.io);
        waitFor (v, "Check", 20);
        for (auto& t : View::templates()) if (t->getStringAttribute ("name") == "Amp in a ring of eight mics") v.applyTemplate (*t);
        picture (v, "20 ring");
        v.setRing (true, 8);
        check (button (v, "Check") == nullptr, "eight mics at once wait for eight inputs");
        picture (v, "21 ring too few inputs");
        v.setRing (true, 2);
        bool went = true;
        for (int pass = 0; pass < 4; ++pass)
        {
            for (int m = 0; m < 2; ++m) d->spots[(size_t) m] = ring::spotOf (m, pass, 2);
            press (v, "Check");
            went = went && waitFor (v, "Capture", 30);
            if (pass == 1) picture (v, "22 ring checked");
            press (v, "Capture");
            went = went && waitFor (v, pass < 3 ? "Check" : "Save the pair", 90);
            if (pass == 1) picture (v, "23 ring half way");
        }
        d->spots[0] = -1;
        const auto* x = v.xray();
        check (went && x != nullptr && x->size() == 8, "two mics go round the ring in four passes");
        if (x != nullptr && x->size() == 8)
        {
            bool right = true; juce::String said;
            for (size_t i = 0; i < 8; ++i)
            {
                said << juce::String (x->lateness (i), 1) << " ";
                right = right && x->all()[i]->spot == (int) i && x->all()[i]->timed && std::abs (x->lateness (i) - (double) PretendDevice::kRing[i]) < 0.1 && x->fitOf (i).inverted == (i >= 3 && i <= 5);
            }
            check (right, "every spot's distance is read across the passes, and the ones behind the amp are turned over: " + said);
        }
        picture (v, "24 ring x-ray");
        v.setDepth (100); runFor (100);
        picture (v, "25 ring with depth");
        for (auto* c : v.getChildren()) if (auto* p = dynamic_cast<look::Plate*> (c)) { p->listen.onClick(); runFor (3000); check (router.io.active(), "the ring can be heard in stereo"); p->listen.onClick(); }
        v.setDepth (30);
        const auto before = Package::all().size();
        press (v, "Save the pair");
        check (waitFor (v, "Load the .nam", 120) && Package::all().size() == before + 2, "the left and the right are saved");
        picture (v, "26 pair saved");
        Package l, r;
        for (auto& p : Package::all()) if (p.partner().folder != juce::File()) (p.isRight() ? r : l) = p;
        check (l.folder != juce::File() && l.partner().folder == r.folder && r.partner().folder == l.folder && l.mics().size() == 8 && l.folder.getChildFile ("For Colab").getNumberOfChildFiles (juce::File::findFiles) == 3,
               "each knows the other, the eight mics are kept, and both recordings and the notebook wait in one folder");
        namFile.copyFileTo (l.model());
        v.openPackage (l);
        check (waitFor (v, "Load the .nam", 90), "with the left trained, it asks for the right");
        runFor (1500); waitFor (v, "Load the .nam", 30);
        picture (v, "27 right side next");
        namFile.copyFileTo (r.model());
        v.openPackage (r);
        check (waitFor (v, "Play", 90), "with both, the pair can be heard");
        picture (v, "28 pair listen");
        press (v, "Play"); runFor (300);
        check (router.io.active(), "and it plays");
        v.setGuitar (View::kPickup);
        check (waitFor (v, "New capture", 90) && button (v, "Through it") != nullptr, "a guitar goes through both sides");
        press (v, "Stop"); press (v, "New capture");
        l.folder.deleteRecursively(); r.folder.deleteRecursively();
        // the same ring round a cabinet, in the sweep's few seconds
        d->gain = 4.0f;
        for (auto& t : View::templates()) if (t->getStringAttribute ("name") == "Cabinet in a ring of eight mics") v.applyTemplate (*t);
        v.setRing (true, 2);
        went = true;
        for (int pass = 0; pass < 4; ++pass)
        {
            for (int m = 0; m < 2; ++m) d->spots[(size_t) m] = ring::spotOf (m, pass, 2);
            press (v, "Check"); went = went && waitFor (v, "Capture", 30);
            press (v, "Capture"); went = went && waitFor (v, pass < 3 ? "Check" : "Save the pair", 30);
        }
        d->spots[0] = -1; d->gain = 40.0f;
        press (v, "Save the pair");
        check (went && waitFor (v, "Play", 30) && ir::home().getNumberOfChildFiles (juce::File::findFiles, "*.wav") == 12, "a cabinet's ring is saved as a stereo IR, its two sides, the mono mix and eight mics");
        picture (v, "29 ring IR");
        ir::home().deleteRecursively();
    }
    {
        // the signal goes out as a file, through a rig in another program, and comes back as files
        View v (host, devices, router.io);
        waitFor (v, "Check", 20);
        const auto bounced = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("umbrella-daw");
        bounced.deleteRecursively(); bounced.createDirectory();
        // what a DAW would write: `lead` seconds before it, `late` samples after that, and an amp that distorts
        auto bounce = [&] (const Mono& sent, const juce::String& name, double lead, int late, float drive, double rate, int room = 0)
        {
            Mono y (at (lead) + (size_t) late, 0.0f);
            float low = 0;
            for (float x : sent) { const float a = drive > 0 ? std::tanh (drive * x) : x; low += 0.4f * (a - low); y.push_back (0.5f * low); }
            if (room > 0)   // reflections of its own: the highs differ from mic to mic, the lows agree
            {
                const Mono dry = y; juce::Random rng (room); float was = 0;
                Mono high (dry.size()); for (size_t i = 0; i < dry.size(); ++i) { was += 0.1f * (dry[i] - was); high[i] = dry[i] - was; }
                for (int t = 0; t < 8; ++t) { const auto d = (size_t) (40 + rng.nextInt (400)); const float g = t % 2 == 0 ? 0.4f : -0.4f; for (size_t i = d; i < y.size(); ++i) y[i] += g * high[i - d]; }
                const float top = peakOf (y); for (auto& s : y) s *= 0.5f / top;
            }
            y.resize (y.size() + at (1.0), 0.0f);
            if (rate != kRate) y = resample (y, kRate, rate);
            juce::WavAudioFormat wav;
            const auto f = bounced.getChildFile (name + ".wav"); f.deleteFile();
            std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (f.createOutputStream().release(), rate, 2u, 24, {}, 0));
            const float* ch[] { y.data(), y.data() };
            w->writeFromFloatArrays (ch, 2, (int) y.size());
            return f;
        };
        v.setFrom (From::daw); runFor (100);
        picture (v, "40 from a DAW");
        const auto out = bounced.getChildFile ("signal.wav");
        v.saveSignalTo (out); waitFor (v, "Bring it in...", 20);
        const auto sent = TestSignal::load (out);
        check (sent.size() == (size_t) kSignalLength, "the signal is saved for a DAW, sample for sample");
        const auto before = Package::all().size();
        v.bringIn ({ bounce (sent, "Rig", 2.0, 300, 4.0f, 48000.0) });
        check (waitFor (v, "Load the .nam", 90) && Package::all().size() == before + 1, "a stereo bounce that starts two seconds in is a capture");
        const auto notes = Package::all()[0].notes().loadFileAsString();
        check (notes.contains ("recorded in a DAW") && notes.contains ("Rig.wav") && notes.contains ("\"delayRemoved\": 963"), "with where it started, and what it came from");
        Package::all()[0].folder.deleteRecursively();
        press (v, "New capture"); waitFor (v, "Bring it in...", 20);
        v.bringIn ({ bounce (sent, "Rig 44", 0.0, 0, 4.0f, 44100.0) });
        check (waitFor (v, "Load the .nam", 90) && Package::all()[0].notes().loadFileAsString().contains ("44.1 kHz"), "one at 44.1 kHz is converted, and it says so");
        Package::all()[0].folder.deleteRecursively();
        press (v, "New capture"); waitFor (v, "Bring it in...", 20);
        const auto none = Package::all().size();
        v.bringIn ({ bounce (Mono (sent.rbegin(), sent.rend()), "Backwards", 1.0, 0, 0, 48000.0) });
        runFor (200);
        check (waitFor (v, "Bring it in...", 90) && Package::all().size() == none, "a file that isn't the signal is refused");
        picture (v, "41 wrong file");
        v.bringIn ({ bounce (sent, "Mic 10", 1.0, 340, 4.0f, 48000.0), bounce (sent, "Mic 2", 1.0, 300, 3.0f, 48000.0) });
        const bool met = waitFor (v, "Save the mix", 90);
        const auto* x = v.xray();
        check (met && x != nullptr && x->size() == 2 && x->all()[0]->name == "Mic 2" && x->all()[0]->timed && std::abs (x->lateness (1) - 40) < 0.5, "two mics from one session meet on the X-ray, with their distance");
        picture (v, "42 two from a DAW");
        press (v, "Save the mix");
        check (waitFor (v, "Load the .nam", 90), "and their mix is saved");
        Package::all()[0].folder.deleteRecursively();
        press (v, "New capture"); waitFor (v, "Bring it in...", 20);

        v.setRing (true, 1); runFor (100);
        picture (v, "43 ring from a DAW");
        juce::Array<juce::File> eight;
        for (int i = 0; i < 8; ++i) eight.add (bounce (sent, juce::String (i + 1), 1.0, 300 + 15 * i, 3.0f + 0.2f * (float) i, 48000.0, i + 1));
        auto three = eight; three.removeRange (3, 5);
        v.bringIn (three);
        check (waitFor (v, "To the X-ray", 90), "three spots of a ring come in first");
        picture (v, "44 three spots");
        eight.removeRange (0, 3);
        v.bringIn (eight);
        const bool all = waitFor (v, "Save the pair", 120);
        x = v.xray();
        check (all && x != nullptr && x->size() == 8 && x->all()[7]->spot == 7 && std::abs (x->lateness (7) - 105) < 0.5, "then the other five, each on its own spot and as far away as it was");
        for (auto* c : v.getChildren()) if (auto* p = dynamic_cast<look::Plate*> (c))
            check (*std::min_element (p->trimmed().begin(), p->trimmed().end()) < -2.0f, "where they agree is trimmed, by up to " + juce::String (-*std::min_element (p->trimmed().begin(), p->trimmed().end()), 1) + " dB");
        picture (v, "45 ring from a DAW x-ray");
        press (v, "Save the pair");
        check (waitFor (v, "Load the .nam", 120), "and the left and right are saved");
        for (auto& p : Package::all()) if (p.partner().folder != juce::File()) { const auto other = p.partner(); other.folder.deleteRecursively(); p.folder.deleteRecursively(); break; }
        press (v, "New capture"); waitFor (v, "Bring it in...", 20);
        v.setRing (false, 1);

        v.setMake (View::Make::cabinet);
        const auto sweepOut = bounced.getChildFile ("sweep.wav");
        v.saveSignalTo (sweepOut); waitFor (v, "Bring it in...", 20);
        double rate = 0;
        const auto swept = readWav (sweepOut, rate);
        v.bringIn ({ bounce (swept, "Cab", 1.5, 100, 0.0f, 48000.0) });
        check (waitFor (v, "Play", 60), "a sweep recorded in a DAW becomes an IR");
        picture (v, "46 ir from a DAW");
        bounced.deleteRecursively(); ir::home().deleteRecursively();
    }
    {
        // templates, and a cabinet as an IR
        View v (host, devices, router.io);
        waitFor (v, "Check", 20);
        auto use = [&] (const juce::String& name) { for (auto& t : View::templates()) if (t->getStringAttribute ("name") == name) v.applyTemplate (*t); };
        if (auto* d = dynamic_cast<PretendDevice*> (devices.getCurrentAudioDevice())) d->gain = 4.0f;   // a clean amp now
        use ("Cabinet, four mics");
        picture (v, "13 template");
        const auto x = v.currentSetup();
        check (x->getNumChildElements() == 4 && x->getIntAttribute ("make") == 1 && x->getChildElement (3)->getStringAttribute ("input") == "In 4", "the four mic cabinet template sets up four inputs and an IR");
        press (v, "Check");
        check (waitFor (v, "Capture", 30), "a cabinet is checked with a sweep");
        picture (v, "14 cabinet checked");
        press (v, "Capture");
        check (waitFor (v, "Save the mix", 30) && v.xray()->size() == 4 && std::abs (v.xray()->lateness (1) - 23) < 0.1, "its four mics meet on the X-ray");
        press (v, "Save the mix");
        check (waitFor (v, "Play", 30) && ir::home().getNumberOfChildFiles (juce::File::findFiles, "*.wav") == 5, "and are saved as five IRs, the mix and each mic");
        picture (v, "15 IR saved");
        press (v, "Play"); runFor (300);
        check (router.io.active(), "a guitar plays through it");
        v.setGuitar (View::kPickup + 7);
        check (waitFor (v, "New capture", 30) && button (v, "Through the IR") != nullptr, "a neck humbucker takes over while it plays");
        picture (v, "17 IR with a guitar");
        press (v, "Stop"); press (v, "New capture");
        use ("Plugin chain");
        juce::XmlElement n ("Insert"); n.setAttribute ("kind", "NAM"); n.setAttribute ("file", namFile.getFullPathName());
        host.restoreUnit (v.pluginChain().rackOf (0), 1, n, {}); runFor (200);
        picture (v, "16 plugin template");
        check (v.saveTemplate(), "a setup is kept as a template");
        host.setUnit (v.pluginChain().rackOf (0), 1, nullptr); runFor (100);
        const auto own = View::templatesFolder().findChildFiles (juce::File::findFiles, false, "*.xml");
        use ("Room");
        if (! own.isEmpty()) v.applyTemplate (*juce::parseXML (own[0]));
        runFor (200);
        check (own.size() == 1 && v.pluginChain().unit (1) != nullptr && v.pluginChain().unit (0) == nullptr, "and comes back with its plugins in their slots");
    }
    {
        // the next day: the earlier capture, trained, from the menu
        View v (host, devices, router.io);
        waitFor (v, "Check", 20);
        for (auto& p : Package::all()) if (p.model().existsAsFile()) { v.openPackage (p); break; }
        check (waitFor (v, "Play", 60), "a trained capture opens on Listen");
        picture (v, "7 listen");
        press (v, "Play");
        runFor (300);
        check (router.io.active() && button (v, "Stop") != nullptr, "it plays");
        v.setGuitar (View::kPickup);
        check (waitFor (v, "New capture", 60) && button (v, "Through it") != nullptr && router.io.active(), "a bridge single coil plays through the trained capture");
        picture (v, "18 NAM with a guitar");
        const auto mine = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("mine", ".wav");
        writeWav (mine, guitar::play (guitar::pickups()[2]));
        v.useOwnGuitar (mine);
        check (waitFor (v, "New capture", 60) && button (v, "Through it") != nullptr && router.io.active(), "and so does a recording of your own");
        mine.deleteFile();
        v.setGuitar (View::kPassage);
        runFor (200);
        check (button (v, "Original") != nullptr, "and the test passage comes back");
        v.leave();
        check (! router.io.active(), "and closing the window stops it");
    }
    devices.removeAudioCallback (&router);
    devices.closeAudioDevice();
}

// ---- several mics on one amp ----
static std::shared_ptr<const Layer> layer (const char* name, const Mono& signal, const Mono& take, int firstDelay)
{
    const auto r = analyse (signal, take, From::outboard);
    auto l = std::make_shared<Layer>();
    l->name = name; l->audio = r.aligned; l->late = r.delay - firstDelay; l->timed = true;
    return l;
}
// a mic: how far away, how dark, how thin, turned over or not, with its own hiss
static Mono mic (const Mono& amp, double late, float dark, float thin, bool over, int seed)
{
    auto v = shifted (amp, late);
    juce::Random rng (seed);
    float lp = 0, hp = 0, prev = 0;
    for (auto& s : v)
    {
        if (dark > 0) { lp += dark * (s - lp); s = lp; }
        if (thin > 0) { hp = (1 - thin) * (hp + s - prev); prev = s; s = hp; }
        s = (over ? -0.7f : 0.7f) * s + 2.0e-4f * (rng.nextFloat() - 0.5f);
    }
    return v;
}

// ---- eight spots around an amp, as a left and a right ----
static void around (const Mono& x)
{
    bool all = true;
    for (int mics : { 1, 2, 4, 8 })
    {
        std::array<int, ring::kSpots> seen {};
        for (int pass = 0; pass < ring::kSpots / mics; ++pass) for (int m = 0; m < mics; ++m) ++seen[(size_t) ring::spotOf (m, pass, mics)];
        for (int n : seen) all = all && n == 1;
        all = all && ring::spotOf (0, 0, mics) == 0;
    }
    check (all, "1, 2, 4 or 8 mics go round every spot once, from the front");
    const auto fr = ring::sidesOf (0), le = ring::sidesOf (2), ba = ring::sidesOf (4), ri = ring::sidesOf (6);
    check (std::abs (fr.left - fr.right) < 1e-6f && std::abs (ba.left - ba.right) < 1e-6f && le.left > 0.999f && le.right < 1e-6f && ri.right > 0.999f && ri.left < 1e-6f, "front and back go to both sides, left and right to their own");

    const auto a = amp (x, 412);
    const double late[] { 0, 14.3, 40.6, 75.2, 96.7, 70.4, 37.1, 12.8 };
    Layers eight;
    for (int i = 0; i < ring::kSpots; ++i)
    {
        auto l = std::make_shared<Layer> (*layer (ring::names[(size_t) i], x, mic (a, late[i], i >= 3 && i <= 5 ? 0.35f : 0.0f, 0, i >= 3 && i <= 5, 20 + i), 412));
        l->spot = i; eight.push_back (l);
    }
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    const XRay r (x, eight);
    std::vector<LayerSetting> set (8);
    const auto tight = mixPair (r, set, true);
    std::printf ("      eight layers X-rayed and mixed in %.1f s\n", (juce::Time::getMillisecondCounterHiRes() - t0) / 1000);
    const auto one = mix (r, set, true);
    auto both = tight.left; for (size_t i = 0; i < both.size(); ++i) both[i] += tight.right[i];
    auto offset = [] (const Mono& p, const Mono& q) { const Mono s (p.begin() + (long) at (20), p.begin() + (long) at (24)), t (q.begin() + (long) (at (20) - 200), q.begin() + (long) (at (24) + 200)); return latency::correlate (s, t, 0, 400).lag - 200; };
    check (offset (tight.left, tight.right) == 0 && offset (one, tight.left) == 0, "the left and the right are in step with each other, and with the mono mix");
    check (analyse (x, tight.left, From::outboard).usable && analyse (x, tight.right, From::outboard).usable, "and both can be trained");
    const double near = errorRatio (tight.left, at (20), tight.right, at (20), at (20));
    for (auto& s : set) s.apart = 1.0;
    const auto wide = mixPair (r, set, true);
    const double far = errorRatio (wide.left, at (20), wide.right, at (20), at (20));
    check (far > near * 2, "the real distances set the two sides further apart: " + juce::String (100 * near, 1) + "% different, then " + juce::String (100 * far, 1) + "%");
    // what piles up is trimmed: the blend's own build-up, measured on the recordings, comes out even
    for (auto& s : set) s.apart = 0;
    {
        // four mics that share the lows and go their own ways above 1 kHz: they pile up below it
        Layers four;
        for (int i = 0; i < 4; ++i)
        {
            auto l = std::make_shared<Layer> (*eight[0]);
            Mono own (l->audio.size());
            float low = 0, low2 = 0;
            const Mono other = l->audio;
            const size_t late = i == 0 ? 0 : 900 + 1100 * (size_t) i;   // its own highs: the same sound at another time doesn't agree with the others
            for (size_t s = 0; s < own.size(); ++s)
            {
                low += 0.12f * (l->audio[s] - low);
                const float o = s >= late ? other[s - late] : 0.0f; low2 += 0.12f * (o - low2);
                own[s] = low + (o - low2);
            }
            l->audio = own; l->spot = -1; four.push_back (l);
        }
        const XRay q (x, four);
        const std::vector<LayerSetting> flat (4);
        const auto cut = q.pileUp (flat, false);
        auto over = [&] (const XRay::Curve& c, double from, double to) { double s = 0; int n = 0; for (int p = 0; p < XRay::kPoints; ++p) if (XRay::hz (p) >= from && XRay::hz (p) <= to) { s += c[(size_t) p]; ++n; } return s / n; };
        check (over (cut, 100, 300) < -3 && over (cut, 4000, 8000) > -1.5, "mics that agree in the lows pile up there, and are trimmed there: " + juce::String (over (cut, 100, 300), 1) + " dB, and " + juce::String (over (cut, 4000, 8000), 1) + " above 4 kHz");
        auto tone = [&] (const Mono& v) { auto l = std::make_shared<Layer>(); l->audio = v; return XRay (x, { l }).curve (0, {}); };
        const auto plain = tone (mix (q, flat, true)), trimmed = tone (mix (q, flat, true, 0, 1e9, true));
        const double got = (over (trimmed, 100, 300) - over (trimmed, 4000, 8000)) - (over (plain, 100, 300) - over (plain, 4000, 8000)), want = over (cut, 100, 300) - over (cut, 4000, 8000);
        check (std::abs (got - want) < 0.3, "and the saved blend is trimmed by what the X-ray says: " + juce::String (got, 2) + " and " + juce::String (want, 2) + " dB");
        const auto t = mix (q, flat, true, 0, 1e9, true);
        check (analyse (x, t, From::outboard).delay == analyse (x, mix (q, flat, true), From::outboard).delay, "without moving it in time");
        check (*std::max_element (cut.begin(), cut.end()) <= 0.0f, "and nothing is ever turned up");
    }
    {
        // the same mic twice agrees everywhere alike: that is only loudness
        const XRay q (x, { eight[0], std::make_shared<Layer> (*eight[0]) });
        const auto cut = q.pileUp (std::vector<LayerSetting> (2), false);
        check (*std::min_element (cut.begin(), cut.end()) > -0.1f, "two mics that agree everywhere build up evenly, and nothing is trimmed");
        const auto a = mixPair (r, set, true), b = mixPair (r, set, true, 0, 1e9, true);
        const auto back = [&] (const Pair& p) { return toDb (rmsOf (p.left)) - toDb (rmsOf (p.right)); };
        check (std::abs (back (a) - back (b)) < 0.3 && offset (b.left, b.right) == 0, "a trimmed pair keeps its balance and stays in step");
    }
    for (auto& s : set) s.apart = 1.0;
    bool same = true;
    for (size_t i = 0; i < 8; ++i) same = same && std::abs (r.delayOf (i, set[i], true) - (double) eight[i]->late) < 1e-9 && std::abs (r.lateness (i) - late[i]) < 6;
    check (same, "with all of the distance back, each mic is exactly as late as it was heard");
}

static void mics (const Mono& x)
{
    {
        Mono tone (4000);
        for (size_t i = 0; i < tone.size(); ++i) tone[i] = std::sin (0.3f * (float) i);
        const auto moved = shifted (tone, 12.37), back = shifted (moved, -12.37);
        double worst = 0;
        for (size_t i = 200; i < 3800; ++i) worst = std::max (worst, std::abs ((double) moved[i] - std::sin (0.3 * ((double) i - 12.37))));
        check (worst < 2e-4 && errorRatio (tone, 200, back, 200, 3600) < 1e-7, "a sound can be moved by part of a sample: worst error " + juce::String (worst, 6));
    }
    const auto a = amp (x, 412);
    Layers four { layer ("SM57", x, mic (a, 0, 0, 0, false, 1), 412),
                  layer ("Twin", x, mic (a, 23.4, 0, 0, false, 2), 412),              // the same mic, 17 cm further back
                  layer ("Vin Vet", x, mic (a, 61.7, 0.25f, 0, true, 3), 412),         // darker, further, upside down
                  layer ("TLM102", x, mic (a, 9.2, 0, 0.12f, false, 4), 412) };        // thinner
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    const XRay r (x, four);
    std::printf ("      X-ray of four takes in %.2f s\n", (juce::Time::getMillisecondCounterHiRes() - t0) / 1000);
    std::vector<LayerSetting> set (4);
    juce::String found;
    for (size_t i = 0; i < 4; ++i) found << four[i]->name << " " << juce::String (r.lateness (i) - r.lateness (0), 2) << (r.fitOf (i).inverted ? " upside down  " : "  ");
    const double base = r.lateness (0);
    check (std::abs (r.lateness (1) - base - 23.4) < 0.05 && ! r.fitOf (1).inverted, "a mic further back is found to part of a sample: " + found);
    check (std::abs (r.lateness (2) - base - 61.7) < 6 && r.fitOf (2).inverted, "a dark mic, upside down, is found too");
    check (std::abs (r.lateness (3) - base - 9.2) < 6 && ! r.fitOf (3).inverted, "and a thin one");

    check (r.alike (0, 1, set) > 0.98 && r.alike (0, 1, set, false) < 0.7, "the same mic twice is alike once lined up: " + juce::String (100 * r.alike (0, 1, set), 1) + "%, before " + juce::String (100 * r.alike (0, 1, set, false), 1) + "%");
    const auto t = r.twins (set);
    check (t.a == 0 && t.b == 1, "and is the pair with nothing to add");
    check (r.alike (2, 3, set) < r.alike (0, 1, set) - 0.1, "the dark and the thin one are less alike: " + juce::String (100 * r.alike (2, 3, set), 1) + "%");
    const auto low = r.adds (2, set), high = r.adds (3, set);
    check (low.first > 0 && low.second < 1000 && high.first > 700, "the dark one adds " + juce::String (low.first, 0) + " to " + juce::String (low.second, 0) + " Hz, the thin one " + juce::String (high.first, 0) + " to " + juce::String (high.second, 0) + " Hz");

    // the picture of the sum is the sum: measured again on the mix itself
    auto level = [&] (const Mono& v, double from, double to)
    {
        auto l = std::make_shared<Layer>(); l->audio = v;
        const XRay m (x, { l });
        const auto c = m.curve (0, {}); double s = 0; int n = 0;
        for (int p = 0; p < XRay::kPoints; ++p) if (XRay::hz (p) >= from && XRay::hz (p) <= to) { s += c[(size_t) p]; ++n; }
        return s / n;
    };
    auto drawn = [&] (const XRay::Curve& c, double from, double to)
    {
        double s = 0; int n = 0;
        for (int p = 0; p < XRay::kPoints; ++p) if (XRay::hz (p) >= from && XRay::hz (p) <= to) { s += c[(size_t) p]; ++n; }
        return s / n;
    };
    {
        // the same mic twice, one a tenth as loud as it was: matched, and their sum is drawn right on top of them
        auto quiet = std::make_shared<Layer> (*four[0]);
        for (auto& v : quiet->audio) v *= 0.1f;
        const XRay two (x, { four[0], quiet });
        const std::vector<LayerSetting> s (2);
        const auto one = two.curve (0, {}), other = two.curve (1, {}), both = two.together (s, true);
        check (std::abs (one[90] - other[90]) < 0.1 && std::abs (one[90] - both[90]) < 0.1, "however loud they came in, the sum is drawn on their scale: " + juce::String (one[90], 2) + ", " + juce::String (both[90], 2) + " dB");
    }
    set[1].levelDb = -6; set[3].on = false;
    const auto sum = mix (r, set, true), raw = mix (r, set, false);
    const auto lined = r.together (set, true), before = r.together (set, false);
    const double a1 = level (sum, 200, 400) - level (sum, 2000, 4000), a2 = drawn (lined, 200, 400) - drawn (lined, 2000, 4000);
    const double b1 = level (raw, 200, 400) - level (raw, 2000, 4000), b2 = drawn (before, 200, 400) - drawn (before, 2000, 4000);
    check (std::abs (a1 - a2) < 0.3 && std::abs (b1 - b2) < 0.3, "the mix is what the X-ray draws: " + juce::String (a1, 2) + " and " + juce::String (a2, 2) + " dB, before " + juce::String (b1, 2) + " and " + juce::String (b2, 2));
    check (drawn (lined, 300, 3000) > drawn (before, 300, 3000) + 2, "lined up, it is " + juce::String (drawn (lined, 300, 3000) - drawn (before, 300, 3000), 1) + " dB fuller from 300 Hz to 3 kHz");
    check (analyse (x, sum, From::outboard).usable, "and it passes the checks: " + say (analyse (x, sum, From::outboard)));
    // nudging and turning over by hand
    auto off = set; off[1].nudge = 24; off[2].flip = true;
    check (drawn (r.together (off, true), 300, 3000) < drawn (lined, 300, 3000) - 1, "a nudge and a flip by hand are followed");

    // a take of the quick passage alone reads the same
    {
        const Mono q (x.begin() + (long) at (kQuickFrom), x.begin() + (long) at (kQuickTo));
        const auto aq = amp (q, 412);
        Layers two;
        for (double late : { 0.0, 23.4 })
        {
            const auto p = analyse (q, mic (aq, late, 0, 0, false, 5), From::outboard, kQuickFrom);
            auto l = std::make_shared<Layer>(); l->audio = p.aligned; l->start = kQuickFrom; l->late = p.delay - 412; two.push_back (l);
        }
        const XRay s (x, two);
        check (std::abs (s.lateness (1) - s.lateness (0) - 23.4) < 0.05, "the twelve-second check already tells: " + juce::String (s.lateness (1) - s.lateness (0), 2));
        juce::Random rng (9);
        auto n = std::make_shared<Layer>(); n->audio.resize (x.size());
        for (auto& v : n->audio) v = 0.2f * (rng.nextFloat() - 0.5f);
        check (! XRay (x, { four[0], n }).fitOf (1).found, "something else entirely isn't lined up with it");
    }
    juce::String err;
    const auto temp = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("umbrella-mics", "");
    const auto p = Package::save (temp, "Four mics", analyse (x, sum, From::outboard), From::outboard, "a test", err);
    const bool saved = p.saveMics (r, set);
    double rate = 0;
    const auto again = readWav (p.mics()[1], rate);
    check (saved && p.mics().size() == 4 && again.size() == x.size() && juce::JSON::parse (p.notes())["mics"].size() == 4, "every mic is saved with the mix, lined up");
    // the same mic twice, lined up, differs only by its hiss
    check (errorRatio (readWav (p.mics()[0], rate), at (20), again, at (20), at (20)) < 1.0e-4, "and the two alike come out the same");
    temp.deleteRecursively();
}

// ---- a cabinet and a room, as impulse responses ----
static void impulses()
{
    const auto sent = ir::sweep (false);
    // a speaker of sorts: ringing at 110 Hz and 2.4 kHz
    Mono cab (3000);
    for (size_t i = 0; i < cab.size(); ++i) { const float t = (float) i / 48000.0f; cab[i] = 0.5f * std::exp (-t * 90) * std::sin (691.0f * t) + 0.6f * std::exp (-t * 1500) * std::cos (15080.0f * t); }
    auto play = [&] (const Mono& what, const Mono& h, int late, float over, float bend = 0)
    {
        Mono in = what; in.resize (what.size() + at (1.5), 0.0f);
        if (bend > 0) for (auto& s : in) s += bend * s * s;
        auto y = ir::convolve (in, h), o = Mono (y.size(), 0.0f);
        juce::Random rng (4);
        for (size_t i = 0; i < o.size(); ++i) o[i] = (i >= (size_t) late ? over * y[i - (size_t) late] : 0.0f) + 2.0e-5f * (rng.nextFloat() - 0.5f);
        return o;
    };
    // how far one is from another once both are as loud, over what a speaker plays; the two may start a few samples apart
    auto apart = [] (const Mono& a, const Mono& b)
    {
        Mono pad (64, 0.0f); pad.insert (pad.end(), b.begin(), b.end());
        const auto m = latency::correlate (a, pad, 0, 128);
        return 1.0 - (double) m.score * m.score;
    };
    const auto r = ir::analyseSweep (sent, play (sent, cab, 700, 0.004f), From::outboard);
    check (r.usable && std::abs (r.delay - 700) < 20, "a cabinet is swept: " + say (r));
    const auto h = ir::impulse (r.aligned, sent, false);
    check (h.sound.size() == (size_t) ir::kCabinet && apart (cab, h.sound) < 0.01, "and its IR is the cabinet: " + juce::String (100 * apart (cab, h.sound), 2) + "% off");
    const auto bent = ir::analyseSweep (sent, play (sent, cab, 700, 0.004f, 1.2f), From::outboard);
    check (problem (bent, "Distortion"), "an amp that distorts is refused as an IR: " + say (bent));
    check (problem (ir::analyseSweep (sent, Mono (sent.size() + 72000, 0.0f), From::outboard), "Level"), "so is silence");
    Mono hiss (sent.size() + 72000); juce::Random n (8); for (auto& s : hiss) s = 0.2f * (n.nextFloat() - 0.5f);
    check (problem (ir::analyseSweep (sent, hiss, From::outboard), "Delay"), "and another sound");

    // two mics on it, one further away and upside down
    Layers two; int first = 0;
    for (int i = 0; i < 2; ++i)
    {
        const auto p = ir::analyseSweep (sent, play (sent, cab, 700 + 35 * i, i == 0 ? 0.004f : -0.003f), From::outboard);
        if (i == 0) first = p.delay;
        auto l = std::make_shared<Layer>(); l->name = i == 0 ? "SM57" : "Vin Vet"; l->audio = p.aligned; l->start = ir::kStart; l->late = p.delay - first; l->timed = true;
        two.push_back (l);
    }
    const XRay x (ir::whole (sent), two);
    check (std::abs (x.lateness (1) - 35) < 0.05 && x.fitOf (1).inverted, "two mics on a cabinet are lined up on the sweep: " + juce::String (x.lateness (1), 2));
    const auto temp = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("umbrella-ir", "");
    juce::String err; double rate = 0;
    const std::vector<LayerSetting> set (2);
    const auto f = ir::save (temp, "4x12", mix (x, set, true), sent, false, &x, set, err);
    const auto g = ir::save (temp, "4x12", mix (x, set, true), sent, false, nullptr, set, err);
    const auto back = readWav (f, rate);
    check (err.isEmpty() && rate == kRate && apart (cab, back) < 0.01 && f != g && temp.getNumberOfChildFiles (juce::File::findFiles) == 4, "the mix and each mic are saved as IRs, never over an earlier one");
    temp.deleteRecursively();

    // a room, two seconds long. It is white up to 24 kHz and the sweep stops at 20, so a sixth of it is out of reach.
    const auto longer = ir::sweep (true);
    Mono room (at (2.5)); juce::Random q (6);
    for (size_t i = 0; i < room.size(); ++i) room[i] = (i == 0 ? 1.0f : 0.12f * (q.nextFloat() - 0.5f) * 2.0f) * std::exp (-(float) i / 14000.0f);
    const auto s = ir::analyseSweep (longer, play (longer, room, 300, 0.05f), From::outboard);
    const auto tail = ir::impulse (s.aligned, longer, true);
    check (s.usable && tail.sound.size() > at (1.2) && tail.sound.size() < at (3.5) && apart (room, tail.sound) < 0.2,
           "a room comes out whole and no longer than it rings: " + juce::String ((double) tail.sound.size() / kRate, 2) + " s, " + juce::String (100 * apart (room, tail.sound), 1) + "% off (" + say (s) + ")");
}

// ---- the test guitar ----
static void guitars (const juce::File& namFile)
{
    auto energy = [] (const Mono& v, double hz)   // around one frequency
    {
        double re = 0, im = 0;
        for (size_t i = 0; i < v.size(); ++i) { const double w = 0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * (double) i / (double) v.size()), p = juce::MathConstants<double>::twoPi * hz * (double) i / kRate; re += w * v[i] * std::cos (p); im += w * v[i] * std::sin (p); }
        return std::sqrt (re * re + im * im);
    };
    {
        // a pickup a quarter of the way along an open A can't hear its fourth overtone, and one at the bridge can
        guitar::Pickup quarter { "", "", 648, { 162, 0 }, 0, 0, 5000, 1, 0 }, bridge = quarter; bridge.at = { 38, 0 };
        Mono a (at (1.0), 0.0f), b = a;
        guitar::pluck (a, quarter, { 0, 0.9, 1, 0, 0.8 }, 110.0, 0, 1); guitar::pluck (b, bridge, { 0, 0.9, 1, 0, 0.8 }, 110.0, 0, 1);
        const double q = energy (a, 440.2) / energy (a, 110), r = energy (b, 440.2) / energy (b, 110);
        check (q < 0.02 && r > 0.3, "a pickup doesn't hear an overtone that stands still above it: " + juce::String (q, 4) + " against " + juce::String (r, 2));
    }
    auto bright = [] (const Mono& v) { const auto b = bandsOf (v, 0, v.size()); return (b[5] + b[6]) / 2 - (b[1] + b[2]) / 2; };
    juce::String said; bool sound = true; std::map<juce::String, float> how;
    const auto pictures = juce::SystemStats::getEnvironmentVariable ("MDAW_GUITARS", {});
    std::unique_ptr<nam::DSP> amp; juce::String err;
    if (pictures.isNotEmpty()) amp = openNam (namFile, err);
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    for (auto& p : guitar::pickups())
    {
        const auto v = guitar::play (p);
        const auto name = juce::String (p.group) + ", " + p.name;
        how[name] = bright (v);
        sound &= v.size() == at (guitar::kSeconds) && peakOf (v) < 0.95f && std::abs (toDb (rmsOf (v)) + 24.0f - p.level) < 0.3f;
        for (float s : v) sound &= std::isfinite (s);
        said << name << " " << juce::String (how[name], 2) << "; ";
        if (pictures.isNotEmpty()) { writeWav (juce::File (pictures).getChildFile (name + " - dry.wav"), v); if (amp != nullptr) writeWav (juce::File (pictures).getChildFile (name + " - amp.wav"), through (*amp, v)); }
    }
    std::printf ("      all the guitars in %.1f s\n", (juce::Time::getMillisecondCounterHiRes() - t0) / 1000);
    check (sound, "every guitar plays, at its own level and without clipping");
    check (how["Single coil, two pickups, Bridge"] > how["Single coil, two pickups, Neck"] + 0.05f && how["Humbucker, Bridge"] > how["Humbucker, Neck"] + 0.05f && how["Single coil, two pickups, Bridge"] > how["Humbucker, Bridge"],
           "the bridge is brighter than the neck, and a single coil than a humbucker: " + said);
}

// ---- the Edit step ----
static double sineThrough (const EditSettings& s, double hz, float level)   // dB gain of a steady sine
{
    Mono v (at (2.0));
    for (size_t i = 0; i < v.size(); ++i) v[i] = level * (float) std::sin (juce::MathConstants<double>::twoPi * hz * (double) i / kRate);
    const auto e = applyEdits ({ v }, s);
    return toDb (rmsOf (e.sides[0], at (1.0)) / rmsOf (v, at (1.0)));
}
static void edits()
{
    EditSettings s;
    s.bands[0] = { 150, 6, 0.7 }; s.bands[1] = { 500, -5, 1.4 }; s.bands[2] = { 2500, 4, 0.8 }; s.bands[3] = { 6000, -8, 0.7 }; s.lowCut = 70; s.highCut = 9000;
    const auto eq = edit::response (s);
    double off = 0;
    for (int p = 4; p < XRay::kPoints; p += 16) off = std::max (off, std::abs (sineThrough (s, XRay::hz (p), 0.1f) - eq[(size_t) p]));
    check (off < 0.05, "the EQ does what its curve shows, within " + juce::String (off, 3) + " dB");

    const auto back = EditSettings::from (juce::JSON::parse (juce::JSON::toString (s.toVar())));
    check (back.bands[2].hz == 2500 && back.bands[3].dB == -8 && back.lowCut == 70 && back.highCut == 9000 && ! back.squeeze && ! back.normalize && ! EditSettings::from ({}).any(), "the settings come back from a capture's notes");

    // a loud stretch between two quiet ones; the click at the start is louder and isn't what the compressor goes by
    Mono v (at (30.0));
    for (size_t i = 0; i < v.size(); ++i) { const double t = (double) i / kRate; v[i] = (float) ((t > 20 && t < 24 ? 0.5 : 0.05) * std::sin (juce::MathConstants<double>::twoPi * 1000 * t)); }
    v[at (1)] = 0.9f;
    const std::vector<Mono> pair { v, [&] { Mono w = v; for (auto& x : w) x *= 0.5f; return w; }() };
    const auto same = applyEdits (pair, {});
    check (same.sides == pair && same.after == same.before, "with nothing set, nothing changes");
    EditSettings c; c.squeeze = true; c.depth = 12; c.ratio = 4; c.attack = 5; c.release = 50;
    const auto e = applyEdits (pair, c);
    auto took = [&] (double a, double b) { return toDb (rmsOf (v, at (a), at (b)) / rmsOf (e.sides[0], at (a), at (b))); };
    check (took (15, 19) < 0.01 && took (22, 23.9) > 6 && took (22, 23.9) < 9.1 && e.most > 7 && e.most <= 9.01f, "the compressor holds the loud part (" + juce::String (took (22, 23.9), 1) + " dB, at most " + juce::String (e.most, 1) + ") and leaves the quiet");
    check (took (24.0, 24.03) > 2 && took (24.0 + 0.13, 24.3) < 0.7, "and has let go before a NAM forgets why: " + juce::String (took (24.13, 24.3), 2) + " dB left");
    double apart = 0; for (size_t i = 0; i < v.size(); i += 7) apart = std::max (apart, (double) std::abs (e.sides[0][i] * 0.5f - e.sides[1][i]));
    check (apart < 1e-5, "a pair keeps its balance through it");
    c.normalize = true; c.peak = -1;
    const auto n = applyEdits (pair, c);
    check (std::abs (toDb (std::max (peakOf (n.sides[0]), peakOf (n.sides[1]))) + 1.0f) < 0.01f && std::abs (n.after + 1.0f) < 0.01f, "normalized, its loudest moment is where it was asked for");
    EditSettings loud; loud.bands[2] = { 1000, 12, 0.8 };
    const auto h = applyEdits (pair, loud);
    check (h.heldBack && peakOf (h.sides[0]) < 0.99f, "a boost that would clip is turned down, and says so");
    check (applyEdits (pair, c, [] { return false; }).sides.empty(), "it can be called off");
}

// needs NAM's own signal, as panel() does
static void editPanel (const juce::File& signal, const juce::File& namFile)
{
    InsertHost host;
    juce::AudioDeviceManager devices;
    devices.addAudioDeviceType (std::make_unique<PretendType>());
    devices.setCurrentAudioDeviceType ("Pretend", true);
    devices.initialise (4, 4, nullptr, true, "Pretend interface");
    Router router;
    devices.addAudioCallback (&router);
    check (TestSignal::adopt (signal), "the signal is in place");
    const auto x = TestSignal::load (TestSignal::file());
    const auto y = boomyAmp (x, 6.0f);
    const auto r = analyse (x, y, From::outboard);
    auto right = r; for (auto& v : right.aligned) v *= 0.7f;
    juce::String err;
    const auto one = Package::save (Package::home(), "Mustang", r, From::outboard, "a test", err);
    const auto left = Package::savePair (Package::home(), "Ring", r, right, From::outboard, "a test", err);
    check (r.usable && err.isEmpty(), "a capture and a pair are there: " + err);
    const auto untouched = one.recording().loadFileAsString().hashCode64();
    auto editor = [] (View& v) { for (auto* c : v.getChildren()) if (auto* p = dynamic_cast<look::EditPlate*> (c)) return p; return (look::EditPlate*) nullptr; };
    auto worked = [] (View& v) { for (int i = 0; i < 400 && v.editedNow() == nullptr; ++i) runFor (50); runFor (700); return v.editedNow() != nullptr; };
    {
        View v (host, devices, router.io);
        waitFor (v, "Check", 20);
        v.openPackage (one);
        check (waitFor (v, "Edit...", 30), "a saved capture can be edited");
        picture (v, "50 train with edit");
        press (v, "Edit...");
        check (waitFor (v, "Back", 30) && button (v, "Save the edit") == nullptr && worked (v), "it opens, with nothing to save yet");
        picture (v, "51 edit");
        EditSettings s; s.bands[0] = { 110, -4.5, 0.7 }; s.bands[1] = { 420, -3, 1.0 }; s.bands[2] = { 2600, 5, 0.9 }; s.bands[3] = { 7000, 3, 0.7 };
        s.lowCut = 70; s.squeeze = true; s.depth = 20; s.ratio = 4; s.attack = 5; s.release = 40; s.normalize = true;
        v.setEdit (s);
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        for (int i = 0; i < 400 && (v.editedNow()->most == 0.0f); ++i) runFor (20);
        std::printf ("      worked out in %.2f s\n", (juce::Time::getMillisecondCounterHiRes() - t0) / 1000);
        check (std::abs (v.editedNow()->after + 1.0f) < 0.01f && v.editedNow()->most > 3, "EQ, compressor and normalizer are worked out: " + juce::String (v.editedNow()->most, 1) + " dB taken off");
        picture (v, "52 edited");
        auto* p = editor (v);
        p->listen.onClick(); runFor (300);
        check (router.io.active() && router.io.choseCaptured(), "the edit plays");
        p->original.setToggleState (true, juce::sendNotificationSync); p->original.onClick(); runFor (100);
        check (router.io.active() && ! router.io.choseCaptured(), "and the original, while it plays");
        // the third handle, dragged with the mouse
        auto mouse = [p] (juce::Point<float> at, juce::Point<float> from) { return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), at, juce::ModifierKeys::leftButtonModifier, 0, 0, 0, 0, 0, p, p, juce::Time::getCurrentTime(), from, juce::Time::getCurrentTime(), 1, true); };
        juce::Point<float> grab;
        for (float px = 20; px < 480 && grab.isOrigin(); px += 3) for (float py = 60; py < 340; py += 3) { p->mouseMove (mouse ({ px, py }, { px, py })); if (p->getMouseCursor() == juce::MouseCursor::DraggingHandCursor && px > 260) { grab = { px + 9, py + 3 }; break; } }
        p->mouseDown (mouse (grab, grab)); p->mouseDrag (mouse (grab.translated (20, 40), grab)); 
        picture (v, "53 dragging");
        p->mouseUp (mouse (grab.translated (20, 40), grab));
        check (p->settings().bands[2].dB < 3 && p->settings().bands[2].hz > 2600, "a handle follows the mouse: " + juce::String (p->settings().bands[2].hz, 0) + " Hz, " + juce::String (p->settings().bands[2].dB, 1) + " dB");
        runFor (1500);
        check (router.io.active(), "and it goes on playing");
        const auto before = Package::all().size();
        press (v, "Save the edit");
        check (waitFor (v, "Load the .nam", 60) && ! router.io.active() && Package::all().size() == before + 1, "the edit is saved as a capture of its own");
        picture (v, "54 edit saved");
        const Package e { Package::home().getChildFile ("Mustang edited") };
        double rate = 0;
        const auto kept = readWav (e.original(), rate), out = readWav (e.recording(), rate), was = readWav (one.recording(), rate);
        const auto info = juce::JSON::parse (e.notes());
        check (kept == was && out.size() == was.size() && std::abs (toDb (peakOf (out)) + 1.0f) < 0.01f && e.notebook().existsAsFile() && info["editedFrom"].toString() == "Mustang" && EditSettings::from (e.edit()).bands[2].dB == p->settings().bands[2].dB,
               "with what it was made from, its settings and the notebook");
        check (one.recording().loadFileAsString().hashCode64() == untouched && ! one.original().exists(), "and the capture itself isn't touched");
        const auto again = analyse (x, [&] { Mono m = out; m.resize (m.size() + at (1.5), 0.0f); return m; }(), From::plugins);
        check (! problem (again, "Delay") && again.repeat < 0.01 && std::abs (again.delay) < 60, "NAM's trainer will find it steady: " + say (again));
        // edited again, it starts from the capture and not from the edit
        press (v, "Edit...");
        check (waitFor (v, "Save the edit", 30) && worked (v) && std::abs (v.editedNow()->before - toDb (peakOf (was))) < 0.01f, "opened again, its settings are back and it starts from the capture as it was made");
        press (v, "Back");
        check (waitFor (v, "Load the .nam", 30), "and Back leaves it as it is");
        // a pair, one side of it trained already
        namFile.copyFileTo (left.model());
        v.openPackage (left); waitFor (v, "Edit...", 60); runFor (2000); waitFor (v, "Edit...", 60);
        press (v, "Edit..."); waitFor (v, "Back", 30);
        s.normalize = true; v.setEdit (s); worked (v);
        check (v.editedNow()->sides.size() == 2, "a pair is edited together");
        picture (v, "55 pair");
        press (v, "Save the pair");
        const Package l { Package::home().getChildFile ("Ring edited L") };
        check (waitFor (v, "Load the .nam", 60) && l.partner().name() == "Ring edited R" && l.partner().partner().folder == l.folder && l.forColab().getNumberOfChildFiles (juce::File::findFiles) == 3, "and saved as a pair, ready for Colab");
        const auto a = readWav (l.recording(), rate), b = readWav (l.partner().recording(), rate);
        check (std::abs (rmsOf (b) / rmsOf (a) - 0.7) < 0.002, "with its balance kept");
        press (v, "New capture");
        check (waitFor (v, "Check", 5), "then it is ready for another");
    }
    // with the .nam there: from Listen as well
    namFile.copyFileTo (one.model());
    {
        View v (host, devices, router.io);
        waitFor (v, "Check", 20);
        v.openPackage (one);
        check (waitFor (v, "Play", 60) && button (v, "Edit...") != nullptr, "a trained capture can be edited too");
        picture (v, "56 listen with edit");
        press (v, "Edit..."); waitFor (v, "Back", 30);
        EditSettings s; s.normalize = true; v.setEdit (s); worked (v);
        picture (v, "57 trained");
        press (v, "Back");
        check (waitFor (v, "Play", 60), "and Back goes to Listen");
        for (auto& t : { View::Make::cabinet }) { press (v, "New capture"); v.setMake (t); }
        check (button (v, "Edit...") == nullptr, "an IR has no Edit step");
    }
    devices.removeAudioCallback (&router);
}

// finished NAMs and IRs, blended into one. MDAW_TEST_BLEND: real ones to blend too, a path on each line; what comes out
// is kept beside the pictures.
static void blendPanel (const juce::File& signal, const juce::File& namFile)
{
    InsertHost host;
    juce::AudioDeviceManager devices;
    devices.addAudioDeviceType (std::make_unique<PretendType>());
    devices.setCurrentAudioDeviceType ("Pretend", true);
    devices.initialise (4, 4, nullptr, true, "Pretend interface");
    Router router;
    devices.addAudioCallback (&router);
    check (TestSignal::adopt (signal), "the signal is in place");
    const auto files = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("umbrella-blend", "");
    files.createDirectory();
    auto said = [] (View& v) { return v.words(); };
    {
        View v (host, devices, router.io);
        waitFor (v, "Check", 20);
        v.setFrom (From::daw); runFor (100);
        check (button (v, "Blend NAMs or IRs...") != nullptr, "a blend is offered beside the DAW");
        picture (v, "60 blend");

        // two IRs of one box: the second later, quieter, upside down and brighter
        Mono a (4000, 0.0f), b (4000, 0.0f);
        for (int i = 0; i < 2000; ++i) a[(size_t) (40 + i)] = (float) (std::exp (-i / 60.0) * std::cos (i * 0.12));
        for (int i = 0; i < 2000; ++i) b[(size_t) (247 + i)] = -0.3f * (a[(size_t) (40 + i)] - (i > 0 ? 0.4f * a[(size_t) (39 + i)] : 0.0f));
        const auto one = files.getChildFile ("Box 1.wav"), two = files.getChildFile ("Box 2.wav");
        writeWav (one, a); writeWav (two, b, &b);
        v.blend ({ one });
        check (said (v).contains ("two or more"), "one alone is nothing to blend");
        const auto note = files.getChildFile ("note.txt"); note.replaceWithText ("no");
        v.blend ({ one, note });
        check (said (v).contains ("Not all of these"), "and only NAMs and IRs go in");
        v.blend ({ one, two });
        const bool met = waitFor (v, "Save the mix", 60);
        const auto* x = v.xray();
        check (met && x != nullptr && x->size() == 2 && std::abs (x->lateness (1) - 207) < 1.5 && x->fitOf (1).inverted != x->fitOf (0).inverted, "two IRs meet on the X-ray, how late each is found, the upside down one turned over");
        picture (v, "61 two IRs");
        press (v, "Save the mix");
        check (waitFor (v, "Play", 60), "and are saved as one");
        double rate = 0;
        const auto got = readWav (v.irSaved(), rate);
        // its highs against its middle lie between the two it was made of
        auto tilt = [] (const Mono& h)
        {
            auto level = [&h] (double f) { std::complex<double> z; for (size_t i = 0; i < h.size(); ++i) z += (double) h[i] * std::polar (1.0, -juce::MathConstants<double>::twoPi * f * (double) i / kRate); return 20 * std::log10 (std::abs (z)); };
            return level (10000) - level (500);
        };
        const double low = tilt (a), high = tilt (b), here = tilt (got);
        check (here > low + 0.25 * (high - low) && here < high - 0.1 * (high - low), "the blend lies between them at 10 kHz: " + juce::String (low, 1) + ", " + juce::String (here, 1) + ", " + juce::String (high, 1) + " dB");
        ir::home().deleteRecursively();
        press (v, "New capture"); waitFor (v, "Bring it in...", 20);

        // two NAMs that are the same: said so, and their blend is what each of them plays
        const auto n1 = files.getChildFile ("Clean.nam"), n2 = files.getChildFile ("Clean copy.nam"), bad = files.getChildFile ("Broken.nam");
        namFile.copyFileTo (n1); namFile.copyFileTo (n2); bad.replaceWithText ("{}");
        v.blend ({ n1, bad });
        runFor (200); for (int i = 0; i < 600 && ! said (v).contains ("Broken.nam"); ++i) runFor (50);
        check (said (v).contains ("Broken.nam: This .nam can't be read"), "a broken .nam is named: " + said (v));
        v.blend ({ n1, n2 });
        check (waitFor (v, "Save the mix", 120) && v.xray()->size() == 2, "two NAMs meet on the X-ray");
        check (said (v).contains ("100% alike"), "and the same one twice is noticed: " + said (v));
        picture (v, "62 two NAMs");
        press (v, "Save the mix");
        check (waitFor (v, "Load the .nam", 90), "their mix is a capture, ready to train");
        const auto p = Package::all()[0];
        const auto notes = p.notes().loadFileAsString();
        check (notes.contains ("a blend of finished captures") && notes.contains ("A blend of Clean"), "that says what it was made of");
        const auto s = score (n1, TestSignal::load (TestSignal::file()), readWav (p.recording(), rate));
        double oc = 0, cc = 0, oo = 0; for (size_t i = 0; i < s.original.size(); ++i) { oc += (double) s.original[i] * s.captured[i]; cc += (double) s.captured[i] * s.captured[i]; oo += (double) s.original[i] * s.original[i]; }
        const double off = 1.0 - oc * oc / (cc * oo);   // at the same loudness
        check (s.problem.isEmpty() && off < 1e-4, "and plays as they do: " + juce::String (100 * off, 4) + "% off");
        p.folder.deleteRecursively();
        press (v, "New capture"); waitFor (v, "Bring it in...", 20);
        v.setRing (true, 1); runFor (100);
        check (button (v, "Blend NAMs or IRs...") == nullptr, "a ring takes recordings only");
        v.setRing (false, 1);
    }
    if (const auto real = juce::StringArray::fromLines (juce::SystemStats::getEnvironmentVariable ("MDAW_TEST_BLEND", {})); ! real[0].isEmpty())
    {
        View v (host, devices, router.io);
        waitFor (v, "Check", 20);
        v.setFrom (From::daw); runFor (100);
        juce::Array<juce::File> all; for (auto& f : real) if (f.isNotEmpty()) all.add (juce::File (f));
        v.blend (all);
        check (waitFor (v, "Save the mix", 200) && v.xray()->size() == (size_t) all.size(), "real ones meet: " + said (v));
        for (size_t i = 0; i < v.xray()->size(); ++i) std::printf ("      %s, %.1f samples off\n", v.xray()->all()[i]->name.toRawUTF8(), v.xray()->lateness (i));
        picture (v, "63 real ones");
        press (v, "Save the mix");
        const bool isIr = waitFor (v, "Play", 60) && v.irSaved().existsAsFile();
        const auto out = isIr ? v.irSaved() : Package::all()[0].recording();
        out.copyFileTo (juce::File (juce::SystemStats::getEnvironmentVariable ("MDAW_PICTURES", files.getFullPathName())).getChildFile ("blend.wav"));
        picture (v, "64 real ones saved");
    }
    files.deleteRecursively();
    devices.removeAudioCallback (&router);
}

int main()
{
    juce::ScopedJuceInitialiser_GUI gui;
    if (const auto real = juce::SystemStats::getEnvironmentVariable ("MDAW_PANEL_TEST", {}); real.isNotEmpty())
    {
        const auto part = juce::SystemStats::getEnvironmentVariable ("MDAW_PANEL_PART", {});   // "edit", "blend" or "rest": they can run side by side, each with its own HOME
        if (part.isEmpty() || part == "blend") blendPanel (juce::File (real), juce::File (juce::SystemStats::getEnvironmentVariable ("MDAW_TEST_NAM", MDAW_NAM_EXAMPLE)));
        if (part.isEmpty() || part == "edit") editPanel (juce::File (real), juce::File (juce::SystemStats::getEnvironmentVariable ("MDAW_TEST_NAM", MDAW_NAM_EXAMPLE)));
        if (part.isEmpty()) for (auto& p : Package::all()) p.folder.deleteRecursively();   // its own, made just now
        if (part.isEmpty() || part == "rest") panel (juce::File (real), juce::File (juce::SystemStats::getEnvironmentVariable ("MDAW_TEST_NAM", MDAW_NAM_EXAMPLE)));
        std::printf (failures == 0 ? "\nAll passed\n" : "\n%d failed\n", failures);
        return failures == 0 ? 0 : 1;
    }
    const auto temp = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("umbrella-test", "");
    temp.createDirectory();
    const auto x = standIn();

    edits();

    // ---- the checks ----
    {
        const auto r = analyse (x, amp (x, 412), From::outboard);
        check (r.usable && std::abs (r.delay - 412) <= 2, "a good take passes, and its delay is found: " + say (r));
        check (r.aligned.size() == x.size() && r.repeat >= 0 && r.repeat < 0.001, "the recording comes out lined up and exactly as long as the signal");
        check (r.bands[0] >= 0 && *std::max_element (r.bands.begin(), r.bands.end()) == 1.0f, "the eight bands are measured against the strongest");

        auto y = amp (x, 100);
        for (auto& s : y) s = -s;
        const auto u = analyse (x, y, From::outboard);
        check (u.usable && u.inverted && std::abs (u.delay - 100) <= 2, "an upside-down return is noticed and still passes");

        check (problem (analyse (x, Mono (x.size(), 0.0f), From::outboard), "Level"), "a silent return is refused");
        auto c = amp (x, 412, 6.0f, 1.6f);
        for (auto& s : c) s = juce::jlimit (-1.0f, 1.0f, s);
        check (problem (analyse (x, c, From::outboard), "Level"), "a clipped return is refused");
        check (problem (analyse (x, amp (x, 412, 6.0f, 0.02f, 1e-6f), From::outboard), "Level"), "a very quiet return is refused");
        check (problem (analyse (x, amp (x, 412, 6.0f, 0.4f, 0.12f), From::outboard), "Noise"), "a very noisy return is refused");

        auto d = amp (x, 412);
        d.erase (d.begin() + (long) at (90), d.begin() + (long) at (90) + 256);   // the interface dropped a buffer
        check (problem (analyse (x, d, From::outboard), "Delay"), "a dropout in the middle is caught");
        boomyAmps (x, "the stand-in");

        auto k = amp (x, 412), k2 = amp (x, 412, 3.0f);
        std::copy (k2.begin() + (long) at (100), k2.end(), k.begin() + (long) at (100));   // a knob moved
        check (problem (analyse (x, k, From::outboard), "Repeatability"), "a knob moved during the take is caught");

        auto e = amp (x, 412);
        for (size_t i = at (0.4); i < e.size(); ++i) e[i] += 0.6f * e[i - at (0.4)];   // an echo
        check (problem (analyse (x, e, From::outboard), "Tail"), "a delay left on is caught");

        auto s = amp (x, 412);
        s.resize (at (120));
        check (problem (analyse (x, s, From::outboard), "Length"), "a take that stopped early is refused");

        Mono noise (x.size(), 0.0f); juce::Random rng (1);
        for (auto& v : noise) v = 0.3f * (rng.nextFloat() - 0.5f);
        check (problem (analyse (x, noise, From::outboard), "Delay"), "another sound on the input is refused");

        const Mono q (x.begin() + (long) at (kQuickFrom), x.begin() + (long) at (kQuickTo));
        const auto f = analyse (q, amp (q, 900), From::outboard, kQuickFrom);
        check (f.usable && std::abs (f.delay - 900) <= 2, "the quick check finds the same: " + say (f));
    }

    // ---- 44.1 kHz and back ----
    {
        const Mono q (x.begin() + (long) at (10), x.begin() + (long) at (24));
        for (double sr : { 44100.0, 96000.0 })
        {
            // white noise has sound above 20 kHz, so only the playing is compared
            const auto back = resample (resample (q, kRate, sr), sr, kRate);
            const double err = errorRatio (q, at (7.5), back, at (7.5), at (6));
            check (std::abs ((long) back.size() - (long) q.size()) <= 1 && err < 1.0e-6, "to " + juce::String (sr) + " Hz and back: error " + juce::String (err * 100, 6) + "%");
        }
    }

    // ---- the interface: an amp on a cable, in blocks, at 44.1 kHz ----
    {
        const Mono q (x.begin() + (long) at (kQuickFrom), x.begin() + (long) at (kQuickTo));
        DevicePass pass;
        std::vector<float> o0 (256), o1 (256), i0 (256), i1 (256), wire;
        const float* ins[] = { i0.data(), i1.data() };
        float* outs[] = { o0.data(), o1.data() };
        check (! pass.process (ins, 2, outs, 2, 256), "idle, it leaves the interface to the console");
        pass.record (q, 44100.0, 1, { 1, 0 }, -6.0f);
        bool quiet = true;
        std::vector<float> line (700, 0.0f);   // the round trip
        size_t w = 0;
        while (pass.active())
        {
            pass.process (ins, 2, outs, 2, 256);
            for (int i = 0; i < 256; ++i)
            {
                quiet &= o0[(size_t) i] == 0.0f;
                i1[(size_t) i] = line[w]; i0[(size_t) i] = -0.5f * line[(w + 10) % line.size()]; line[w] = o1[(size_t) i]; w = (w + 1) % line.size();
            }
        }
        const auto takes = pass.results();
        const auto r = analyse (q, takes[0], From::outboard, kQuickFrom), second = analyse (q, takes[1], From::outboard, kQuickFrom);
        const int expect = juce::roundToInt ((700 + 256) * kRate / 44100.0);
        check (takes.size() == 2 && second.inverted && std::abs (second.delay - r.delay + juce::roundToInt (10 * kRate / 44100.0)) <= 1, "two mics are recorded in one pass, each from its own input");
        check (pass.finished() && quiet, "it plays only out of the chosen output");
        check (std::abs (r.delay - expect) <= 1, "round trip through the interface: " + juce::String (r.delay) + " samples, expected " + juce::String (expect) + " (" + say (r) + ")");
        check (std::abs (toDb (rmsOf (r.aligned, at (3), at (5))) - toDb (rmsOf (q, at (3), at (5))) + 6.0f) < 0.1f, "the send level is applied");
        pass.audition (Mono (4800, 0.5f), Mono (4800, 0.25f), 48000.0, 0, 1, 0.0f);
        for (int i = 0; i < 10; ++i) pass.process (ins, 2, outs, 2, 256);
        const float first = o0[255];
        pass.choose (true);
        for (int i = 0; i < 40; ++i) pass.process (ins, 2, outs, 2, 256);
        check (std::abs (first - 0.5f) < 1e-4f && std::abs (o1[255] - 0.25f) < 1e-4f, "audition switches between the original and the capture");
        pass.stop();
        check (! pass.active(), "and stops");
    }

    mics (x);
    around (x);
    impulses();
    guitars (juce::File (juce::SystemStats::getEnvironmentVariable ("MDAW_TEST_NAM", MDAW_NAM_EXAMPLE)));

    // ---- a plugin chain: a NAM into an IR, copied from a track ----
    InsertHost host;
    InsertRack track;
    track.prepare (48000.0, 512);
    juce::File ir = temp.getChildFile ("cab.wav");
    {
        Mono h (400, 0.0f);
        for (size_t i = 0; i < h.size(); ++i) h[i] = 0.5f * std::exp (-(float) i / 40.0f) * std::cos (0.2f * (float) i);
        writeWav (ir, h);
        juce::XmlElement n ("Insert"), c ("Insert");
        n.setAttribute ("kind", "NAM"); n.setAttribute ("file", MDAW_NAM_EXAMPLE);
        c.setAttribute ("kind", "IR"); c.setAttribute ("file", ir.getFullPathName());
        const auto e = host.restoreUnit (track, 0, n, {}) + host.restoreUnit (track, 1, c, {});
        check (e.isEmpty(), "a track with a NAM and an IR " + e);
    }
    // ---- the NAM insert's EQ in sessions, and its panel ----
    {
        auto nam = std::dynamic_pointer_cast<NamUnit> (track.units()[0]);
        check (nam != nullptr && (int) nam->place.load() == NamControls::eqBoth && nam->tone[0].load() == 0.0f, "a NAM saved before its EQ was there opens with the EQ flat");
        InsertRack other;
        other.prepare (48000.0, 512);
        nam->place = (float) NamControls::eqAfter; nam->tone[1] = -3.5f; nam->tone[5] = 4.0f; nam->inDb = 2.0f; nam->eqFolded = true;
        const auto e = host.restoreUnit (other, 0, *host.saveUnit (*nam, {}), {});
        auto back = std::dynamic_pointer_cast<NamUnit> (other.units()[0]);
        check (e.isEmpty() && back != nullptr && (int) back->place.load() == NamControls::eqAfter && back->tone[1].load() == -3.5f && back->tone[5].load() == 4.0f
                 && back->inDb.load() == 2.0f && back->eqFolded.load() && ! back->levelsFolded.load(), "the NAM's EQ and its folded section come back with a session");
        if (back != nullptr)
        {
            InsertHost::WithBypass window (host.makeEditor (*back), back, [] {});
            window.setVisible (true);
            auto* editor = window.editor.get();
            const int folded = window.getHeight();
            back->eqFolded = false; back->place = (float) NamControls::eqBoth;      // as undo does: from outside the panel
            juce::MessageManager::getInstance()->runDispatchLoopUntil (150);
            check (window.getHeight() > folded + 100 && editor->getBottom() == window.getHeight(), "the window grows when a section opens: " + juce::String (folded) + " to " + juce::String (window.getHeight()));
            if (const auto to = juce::SystemStats::getEnvironmentVariable ("MDAW_NAM_PICTURE", {}); to.isNotEmpty())
            {
                juce::File (to).deleteFile(); juce::FileOutputStream o ((juce::File (to)));
                juce::PNGImageFormat().writeImageToStream (window.createComponentSnapshot (window.getLocalBounds(), true, 1.5f), o);
            }
        }
        nam->place = (float) NamControls::eqBoth; nam->tone[1] = nam->tone[5] = 0.0f; nam->inDb = 0.0f; nam->eqFolded = false;
    }
    {
        Chain chain;
        check (chain.empty(), "a new chain is empty");
        const auto e = chain.copyFrom (host, track);
        check (e.isEmpty() && chain.names().size() == 2 && chain.unit (0) != track.units()[0], "the track's inserts are copied, not shared: " + chain.names().joinIntoString (" > "));
        Mono y; bool stereo = true;
        chain.begin();
        const bool ran = chain.render (x, y, stereo);
        chain.end();
        const auto r = analyse (x, y, From::plugins);
        check (ran && ! stereo && r.usable, "the chain is captured: " + say (r));
        check (errorRatio (y, 0, x, 0, x.size()) > 0.01, "and it is the chain's sound, not the bare signal");
        // what the track itself puts out for the same sound
        Mono l (x.begin(), x.begin() + (long) at (3)), rr = l, ol (512), orr (512), zero (512, 0.0f);
        for (int i = 0; i < 3; ++i)   // the track takes its units over
        {
            mdaw::StereoBuf in[2] { { zero.data(), zero.data() }, { zero.data(), zero.data() } }, o { ol.data(), orr.data() };
            track.process (in, &o, 512); track.collect();
        }
        track.prepare (48000.0, 512);
        Mono direct;
        for (size_t p = 0; p + 512 <= l.size(); p += 512)
        {
            mdaw::StereoBuf in[2] { { l.data() + p, rr.data() + p }, { zero.data(), zero.data() } }, o { ol.data(), orr.data() };
            track.process (in, &o, 512);
            direct.insert (direct.end(), ol.begin(), ol.end());
        }
        const double err = errorRatio (direct, at (1.0), y, at (1.0), at (1.5));
        check (err < 1.0e-4, "it sounds the same as on the track: error " + juce::String (err * 100, 4) + "%");
        bool stopped = false;
        chain.begin(); stopped = ! chain.render (x, y, stereo, [] (double p) { return p < 0.1; }); chain.end();
        check (stopped, "a capture can be stopped");
    }

    // ---- saving, and the .nam back ----
    {
        // recorded through the example NAM itself, 37 samples late: its own .nam must score as a near perfect match
        auto m = nam::get_dsp (std::filesystem::path (MDAW_NAM_EXAMPLE));
        m->Reset (kRate, 512);
        Mono y (x.size() + at (1.5), 0.0f), in (512), out (512);
        for (size_t p = 0; p < x.size(); p += 512)
        {
            const int n = (int) std::min<size_t> (512, x.size() - p);
            std::copy_n (x.begin() + (long) p, n, in.begin());
            float* i[] = { in.data() }; float* o[] = { out.data() };
            m->process (i, o, n);
            std::copy_n (out.begin(), n, y.begin() + (long) p + 37);
        }
        const auto r = analyse (x, y, From::plugins);
        juce::String err;
        const auto p = Package::save (temp, "Tweed: gain 6", r, From::plugins, "a test", err);
        const auto p2 = Package::save (temp, "Tweed: gain 6", r, From::plugins, "a test", err);
        check (err.isEmpty() && p.recording().existsAsFile() && p2.folder != p.folder, "a capture is saved in its own folder, never over an earlier one: " + p.folder.getFileName() + ", " + p2.folder.getFileName());
        const auto info = juce::JSON::parse (p.notes());
        check (info["name"].toString() == "Tweed: gain 6" && info["checks"].size() >= 4, "with its notes");
        double rate = 0;
        const auto back = readWav (p.recording(), rate);
        check (rate == kRate && back.size() == x.size() && errorRatio (r.aligned, 0, back, 0, back.size()) < 1e-6, "the recording reads back the same: 48 kHz, 3:10");
        const auto s = score (juce::File (MDAW_NAM_EXAMPLE), x, back);
        check (s.problem.isEmpty() && s.error < 0.001, "the right .nam scores " + juce::String (s.error * 100, 3) + "% error" + s.problem);
        const auto wrong = score (juce::File (MDAW_NAM_EXAMPLE), x, r.aligned.empty() ? back : amp (x, 0, 20.0f));
        check (wrong.error > 0.05, "the wrong one doesn't: " + juce::String (wrong.error * 100, 1) + "%");
        const auto junk = temp.getChildFile ("junk.nam"); junk.replaceWithText ("{}");
        check (score (junk, x, back).problem.isNotEmpty(), "a broken .nam is explained");
    }

    // ---- what a .nam says about itself ----
    {
        auto details = [&] (const juce::File& f, const juce::String& what)
        {
            const auto to = temp.getChildFile ("details.nam");
            NamDetails d, back; juce::String score;
            const bool read = NamDetails::read (f, d, score);
            auto n = d; n.values = { juce::String::fromUTF8 ("Caf\xc3\xa9 \"6\" \\ {clean}"), "Someone", "Fender", "Mustang III", "amp_cab", "" };
            const auto problem = n.write (f, to);
            check (read && problem.isEmpty() && NamDetails::read (to, back, score) && back.values == n.values, what + ": the details are written and read back" + problem);
            auto was = juce::JSON::parse (f), is = juce::JSON::parse (to);
            check (juce::JSON::toString (was["weights"]) == juce::JSON::toString (is["weights"]) && juce::JSON::toString (was["config"]) == juce::JSON::toString (is["config"]) && was["metadata"]["loudness"] == is["metadata"]["loudness"] && juce::JSON::toString (was["metadata"]["training"]) == juce::JSON::toString (is["metadata"]["training"]), "and nothing else in it changes");
            // back to what it said: then the file is what it was, letter for letter, where it had them all
            d.write (to, to);
            if (was["metadata"].hasProperty ("gear_make") && ! f.loadFileAsString().contains ("\\u")) check (to.loadFileAsString() == f.loadFileAsString(), "and back again, letter for letter");
        };
        details (juce::File (MDAW_NAM_EXAMPLE), "the example");
        if (const auto real = juce::SystemStats::getEnvironmentVariable ("MDAW_TEST_DETAILS", {}); real.isNotEmpty()) details (juce::File (real), "a trained A2");
        const auto odd = temp.getChildFile ("odd.nam");
        for (auto* text : { R"({"architecture": "WaveNet", "config": {"metadata": {"name": "not this"}}, "weights": [1.5e-3, -2]})", R"({ "metadata": null, "architecture":"LSTM","config":{},"weights":[]})", R"({"config":{"a":"}\"{"},"metadata":{},"weights":[1],"architecture":"Linear"})" })
        { odd.replaceWithText (text); details (odd, "an odd one"); }
        odd.replaceWithText (R"({"architecture": "WaveNet", "config": {)");
        NamDetails d; juce::String score;
        check (! NamDetails::read (odd, d, score) && d.write (odd, odd).isNotEmpty() && odd.getSize() > 0, "a broken one is left alone");
    }

    { double r = 0; check (readWav (temp.getChildFile ("gone.wav"), r).empty(), "a recording that is gone is no trouble"); }
    check (TestSignal::load (temp.getChildFile ("cab.wav")).empty(), "a file that isn't the test signal is refused");
    if (const auto real = juce::SystemStats::getEnvironmentVariable ("MDAW_TEST_SIGNAL", {}); real.isNotEmpty())
    {
        double rate = 0;
        const auto v = readWav (juce::File (real), rate);
        std::printf ("fingerprint 0x%s\n", juce::String::toHexString ((juce::int64) TestSignal::fingerprint (v)).toRawUTF8());
        check (! TestSignal::load (juce::File (real)).empty(), "NAM's own test signal is recognised");
        boomyAmps (v, "NAM's own signal");
        if (const auto cap = juce::SystemStats::getEnvironmentVariable ("MDAW_TEST_NAM", {}); cap.isNotEmpty())
        {
            Chain chain; juce::XmlElement n ("Insert"); n.setAttribute ("kind", "NAM"); n.setAttribute ("file", cap);
            const auto e = host.restoreUnit (chain.rackOf (0), 0, n, {});
            Mono y; bool stereo;
            chain.begin(); const auto t0 = juce::Time::getMillisecondCounterHiRes(); chain.render (v, y, stereo); const auto t1 = juce::Time::getMillisecondCounterHiRes(); chain.end();
            const auto r = analyse (v, y, From::plugins);
            const auto s = score (juce::File (cap), v, r.aligned);
            // the chain levels a NAM to -18 dB, so compare the shape: scale first
            check (e.isEmpty() && r.usable && errorRatio (y, 0, v, 0, v.size()) > 0.01 && s.error < 0.05, "a real capture through the chain in " + juce::String ((t1 - t0) / 1000, 1) + " s: " + say (r) + e + ", scores " + juce::String (s.error * 100, 3) + "% " + s.problem);
        }
    }

    temp.deleteRecursively();
    std::printf (failures == 0 ? "\nAll passed\n" : "\n%d failed\n", failures);
    return failures == 0 ? 0 : 1;
}
