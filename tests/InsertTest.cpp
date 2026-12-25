// Insert slots: an IR with a single impulse must pass audio unchanged, a NAM capture must load and play,
// and the rack must swap units while "audio" runs.
#include <JuceHeader.h>
#include "app/InsertRack.h"
#include "app/Vst3Picker.h"
#include <cstdio>

static int fails = 0;
#define CHECK(c, ...) do { if (! (c)) { std::printf ("FAIL: "); std::printf (__VA_ARGS__); std::printf ("\n"); ++fails; } } while (0)

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    constexpr int N = 256;
    const double sr = 48000.0;
    std::vector<float> il (N), ir (N), ol (N), orr (N);
    mdaw::StereoBuf in { il.data(), ir.data() }, out { ol.data(), orr.data() };
    auto fill = [&] (int k) { for (int i = 0; i < N; ++i) il[(size_t) i] = ir[(size_t) i] = 0.25f * (float) std::sin (0.031 * (k * N + i)); };

    // IR: a unit impulse, written to a temporary WAV
    auto wav = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("mdaw-delta.wav");
    {
        wav.deleteFile();
        juce::WavAudioFormat fmt;
        std::unique_ptr<juce::AudioFormatWriter> w (fmt.createWriterFor (wav.createOutputStream().release(), sr, 1, 24, {}, 0));
        juce::AudioBuffer<float> b (1, 64); b.clear(); b.setSample (0, 0, 1.0f);
        w->writeFromAudioSampleBuffer (b, 0, 64);
    }
    InsertRack rack;
    rack.prepare (sr, N);
    rack.set (0, std::make_shared<IrUnit> (wav));
    juce::Thread::sleep (300);                       // the convolution loads its IR in the background
    for (int k = 0; k < 40; ++k) { rack.collect(); fill (k); rack.process (&in, &out, N); juce::Thread::sleep (2); }
    double err = 0;
    for (int k = 40; k < 60; ++k)
    {
        fill (k); rack.process (&in, &out, N);
        for (int i = 0; i < N; ++i) err = std::max (err, (double) std::abs (ol[(size_t) i] - il[(size_t) i]));
    }
    std::printf ("IR (unit impulse): max difference %g, latency %d\n", err, rack.latencySamples());
    CHECK (err < 1e-3, "a unit-impulse IR should pass audio unchanged (%g)", err);

    // NAM: one of the core library's example captures, in slot 2 after the IR
    const juce::File model (MDAW_NAM_EXAMPLE);
    auto dsp = nam::get_dsp (std::filesystem::path (model.getFullPathName().toStdString()));
    CHECK (dsp != nullptr, "NAM example model should load");
    if (dsp != nullptr)
    {
        rack.set (1, std::make_shared<NamUnit> (std::move (dsp), model));
        for (int k = 0; k < 10; ++k) { rack.collect(); fill (k); rack.process (&in, &out, N); }
        float peak = 0; bool finite = true;
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        const int blocks = (int) (5 * sr / N);
        for (int k = 0; k < blocks; ++k)
        {
            fill (k); rack.process (&in, &out, N);
            for (int i = 0; i < N; ++i) { peak = std::max (peak, std::abs (ol[(size_t) i])); finite &= std::isfinite (ol[(size_t) i]); }
        }
        const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
        std::printf ("NAM (%s): output peak %.3f, %.1f%% of one core\n", model.getFileName().toRawUTF8(), peak, 100.0 * ms / 5000.0);
        CHECK (finite && peak > 1e-4f, "NAM should make sound (peak %g)", (double) peak);
    }

    // the same capture in a 96 kHz session: resampled to its own rate, with the latency reported to the graph
    {
        auto d96 = nam::get_dsp (std::filesystem::path (model.getFullPathName().toStdString()));
        InsertRack r96; r96.prepare (96000.0, N);
        auto unit = std::make_shared<NamUnit> (std::move (d96), model);
        r96.set (0, unit);
        float peak = 0; bool finite = true;
        for (int k = 0; k < 400; ++k)
        {
            r96.collect(); fill (k); r96.process (&in, &out, N);
            if (k > 50) for (int i = 0; i < N; ++i) { peak = std::max (peak, std::abs (ol[(size_t) i])); finite &= std::isfinite (ol[(size_t) i]); }
        }
        std::printf ("NAM at 96 kHz (captured at %.0f Hz): resampling %s, latency %d, peak %.3f\n", unit->trainedRate(),
                     unit->isResampling() ? "on" : "off", r96.latencySamples(), peak);
        CHECK (unit->isResampling() && r96.latencySamples() > 0, "a 48 kHz capture in a 96 kHz session should be resampled");
        CHECK (finite && peak > 1e-4f, "resampled NAM should make sound");
    }

    // the NAM's EQ: before and after the amp are different places, and knobs at 0 or a switch at Off change nothing
    {
        auto nam = [&] { juce::String e; return std::make_shared<NamUnit> (NamUnit::open (model, e), model); };
        auto play = [&] (NamUnit& u)
        {
            u.prepare (sr, N);
            std::vector<float> all;
            for (int k = 0; k < 100; ++k)
            {
                fill (k); auto l = il, r = ir;
                u.process (l.data(), r.data(), N);
                all.insert (all.end(), l.begin(), l.end());
            }
            return all;
        };
        auto plain = nam(), off = nam(), before = nam(), after = nam();
        const auto x = play (*plain);
        off->tone[0] = 9.0f; off->tone[5] = -9.0f; off->place = (float) NamControls::eqOff;
        CHECK (play (*off) == x, "the NAM's EQ switched off should change nothing");
        off->place = (float) NamControls::eqAfter; off->tone[5] = 0.0f;
        CHECK (play (*off) == x, "a Before knob should do nothing with the EQ after the amp only");
        before->tone[0] = 12.0f; after->tone[3] = 12.0f;      // bass
        const auto b = play (*before), a = play (*after);
        CHECK (b != x && a != x && a != b, "bass before and after the amp should each change the sound, differently");
        CHECK (before->inPeak.load() > plain->inPeak.load() * 1.3f && std::abs (after->inPeak.load() - plain->inPeak.load()) < 1e-6f, "only the EQ before the amp should change what goes into it");

        // another capture from the panel: settings stay, a bad file changes nothing
        juce::TemporaryFile junk (".nam");
        junk.getFile().replaceWithText ("not a capture");
        CHECK (before->load (junk.getFile()).isNotEmpty() && before->name() == model.getFileNameWithoutExtension(), "a file that is no capture should be refused");
        CHECK (before->load (model).isEmpty() && before->tone[0].load() == 12.0f, "loading a capture from the panel should keep the settings");
        CHECK (play (*before) == b, "and it should play");

        // the light copies: asked for with the panel's switch, saved with the unit, and back to the full capture exactly
        const auto copies = lightnam::LightLibrary::copy (model, [] (float) { return true; }, 200);
        CHECK (copies.ok(), "the example capture should be studied");
        juce::String e;
        auto light = std::make_shared<NamUnit> (NamUnit::open (model, e), model, copies.toText());
        CHECK (play (*light) == x && light->lightCopies().isEmpty(), "the full capture should play, and carry no copies, until a copy is chosen");
        light->version = (float) lightnam::light;
        const auto l1 = play (*light);
        CHECK (l1 != x && l1 == play (*light) && light->lightCopies() == copies.toText(), "Light should play its copy, the same each time, and carry it");
        light->version = (float) lightnam::coded;
        CHECK (play (*light) != l1, "Coded should be another copy");
        light->version = (float) lightnam::full;
        CHECK (play (*light) == x, "back on Full it should be the capture itself");
    }

    // swap and clear while processing
    rack.set (0, nullptr);
    for (int k = 0; k < 5; ++k) { rack.collect(); fill (k); rack.process (&in, &out, N); }
    rack.set (1, nullptr);
    for (int k = 0; k < 5; ++k) { rack.collect(); fill (k); rack.process (&in, &out, N); }
    rack.collect();
    CHECK (rack.empty(), "rack should be empty");
    for (int i = 0; i < N; ++i) err = std::max (err, (double) std::abs (ol[(size_t) i] - il[(size_t) i]));
    CHECK (err < 1e-3, "an empty rack should pass audio");

    wav.deleteFile();

    {   // the VST3 chooser's search: every word in the name, maker or type, any order, any case
        auto make = [] (juce::String name, juce::String maker, juce::String type)
        {
            Vst3Picker::Entry e; e.path = "/p/" + name + ".vst3"; e.name = name; e.maker = maker; e.type = type;
            Vst3Picker::finish (e);
            return e;
        };
        Vst3Picker p ({ make ("Pro-Q 3", "FabFilter", "Fx|EQ"), make ("VintageVerb", "Valhalla DSP", "Fx|Reverb"),
                        make ("Pro-C 2", "FabFilter", "Fx|Dynamics"), make ("Supermassive", "Valhalla DSP", "Fx|Reverb|Delay") });
        CHECK (p.shown().size() == 4, "everything listed before typing");
        p.setQuery ("reverb");
        CHECK (p.shown().size() == 2, "by type: two reverbs (%d)", (int) p.shown().size());
        p.setQuery ("FAB eq");
        CHECK (p.shown().size() == 1 && p.shown()[0]->name == "Pro-Q 3", "maker and type together find Pro-Q 3");
        p.setQuery ("valhalla delay");
        CHECK (p.shown().size() == 1 && p.shown()[0]->name == "Supermassive", "maker and a second type find Supermassive");
        p.setQuery ("pro-c");
        CHECK (p.shown().size() == 1 && p.shown()[0]->type == "Dynamics", "by name, with its type cleaned up (%s)", p.shown().empty() ? "-" : p.shown()[0]->type.toRawUTF8());
        if (juce::SystemStats::getEnvironmentVariable ("MDAW_PICKER_PNG", {}).isNotEmpty())
        {
            p.setQuery ("fab");
            p.resized();
            auto img = p.createComponentSnapshot (p.getLocalBounds(), true, 1.0f);
            juce::File ("/tmp/vst3-picker.png").deleteFile();
            juce::FileOutputStream os (juce::File ("/tmp/vst3-picker.png"));
            juce::PNGImageFormat().writeImageToStream (img, os);
        }
        p.setQuery ("nothing like it");
        CHECK (p.shown().empty(), "no match, empty list");
    }
    std::printf (fails ? "InsertTest FAILED (%d)\n" : "InsertTest passed\n", fails);
    return fails ? 1 : 0;
}
