// Sessions: save a console with sections, strip settings, an IR insert, an edited take and a cord, open it into a
// fresh console, and check everything came back.
#include <JuceHeader.h>
#include "app/Session.h"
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
        Console c; InsertHost host;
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
        mdaw::Jack from, to;
        c.jackFromName ("tape:9", true, from); c.jackFromName ("in:2", false, to);
        CHECK (c.bay.patch ({ from, to }), "test cord should patch");
        juce::String err;
        CHECK (session::save (c, host, file, err), "save: %s", err.toRawUTF8());
    }
    {
        Console c; InsertHost host;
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
        CHECK (c.bay.cords().size() == 1 && c.jackName (c.bay.cords()[0].from) == "tape:9" && c.jackName (c.bay.cords()[0].to) == "in:2", "cord");
        CHECK (c.deck.reelFolder() == dir.getChildFile ("Reel 1"), "new takes go to the session's reel");
    }
    dir.deleteRecursively();
    std::printf (fails ? "SessionTest FAILED (%d)\n" : "SessionTest passed\n", fails);
    return fails ? 1 : 0;
}
