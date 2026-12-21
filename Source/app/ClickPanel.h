#pragma once

// The click track's settings: when it plays, its sound, levels, subdivisions, count-in, where it goes, and the
// accent pattern of the bar (one key per beat: click to step it Accent > Beat > Off). The keys light as the click
// plays. Everything is kept with the session (Session.h, "Click").
#include <juce_gui_basics/juce_gui_basics.h>
#include "engine/Metronome.h"
#include "InsertRack.h"   // HostPlayHead: the session's tempo and time signature

class ClickPanel final : public juce::Component, private juce::Timer
{
public:
    std::function<void()> onChange;   // the transport's Click button shows whether the click is on

    explicit ClickPanel (mdaw::Metronome& m) : click (m)
    {
        using M = mdaw::Metronome;
        auto combo = [this] (juce::ComboBox& c, std::initializer_list<const char*> items, std::atomic<int>& v, int base, const juce::String& tip)
        {
            int id = 1;
            for (auto* t : items) c.addItem (t, id++);
            c.setSelectedId (v.load() - base + 1, juce::dontSendNotification);
            c.onChange = [this, &c, &v, base] { v = c.getSelectedId() - 1 + base; changed(); };
            c.setTooltip (tip);
            addAndMakeVisible (c);
        };
        combo (when, { "Off", "While recording (and the count-in)", "While playing and recording" }, click.when, 0,
               "When the click plays. It is only on the monitors: bounces, freezes and renders never have it.");
        juce::StringArray sounds;
        for (int s = 0; s < M::kSounds; ++s) sounds.add (M::soundName (s));
        for (int s = 0; s < sounds.size(); ++s) sound.addItem (sounds[s], s + 1);
        sound.setSelectedId (click.sound.load() + 1, juce::dontSendNotification);
        sound.onChange = [this] { click.sound = sound.getSelectedId() - 1; changed(); };
        sound.setTooltip ("The click's sound. Each has its own accent (higher and brighter) and a softer subdivision");
        addAndMakeVisible (sound);
        combo (subdivide, { "None (beats only)", "8th notes", "Triplets", "16th notes" }, click.subdivide, 1,
               "Extra clicks between the beats, at the Subdivision level");
        combo (countIn, { "No count-in", "1 bar", "2 bars", "3 bars", "4 bars" }, click.countInBars, 0,
               "Bars of click before recording starts (Rec from a stop). The take starts on the downbeat after them.");
        combo (output, { "Main outputs (1-2)", "Outputs 3-4 only (headphone feed)", "Main and 3-4" }, click.output, 0,
               "Where the click goes. Outputs 3-4 keep it out of the control room speakers.");

        auto slider = [this] (juce::Slider& s, std::atomic<float>& v, double lo, double hi, double def, const juce::String& tip)
        {
            s.setSliderStyle (juce::Slider::LinearHorizontal);
            s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 20);
            s.setRange (lo, hi, 0.5);
            s.setValue (v.load(), juce::dontSendNotification);
            s.setDoubleClickReturnValue (true, def);
            s.setTextValueSuffix (" dB");
            s.onValueChange = [this, &s, &v] { v = (float) s.getValue(); changed(); };
            s.setTooltip (tip);
            addAndMakeVisible (s);
        };
        slider (level, click.levelDb, -40, 6, -6, "The click's level (double-click: -6 dB)");
        slider (accentLvl, click.accentDb, 0, 12, 4, "How much louder the accented beats are (double-click: +4 dB)");
        slider (subLvl, click.subDb, -24, 0, -9, "How far under the beat the subdivisions sit (double-click: -9 dB)");

        reset.setTooltip ("Accent on beat 1, every other beat a plain click");
        reset.onClick = [this] { click.resetPattern(); refreshKeys(); };
        addAndMakeVisible (reset);
        for (int i = 0; i < M::kMaxBeats; ++i)
        {
            auto& k = keys[(size_t) i];
            k.setTooltip ("Beat " + juce::String (i + 1) + ": click to step it Accent > Beat > Off");
            k.onClick = [this, i]
            {
                auto& p = click.pattern[(size_t) i];
                p = p.load() == mdaw::Metronome::accent ? mdaw::Metronome::beat : p.load() == mdaw::Metronome::beat ? mdaw::Metronome::none : mdaw::Metronome::accent;
                refreshKeys();
            };
            addChildComponent (k);
        }
        for (auto* l : { &whenL, &soundL, &levelL, &accentL, &subL, &subLvlL, &countL, &outL, &patternL })
        {
            l->setColour (juce::Label::textColourId, juce::Colour (0xffc9ced4));
            l->setFont (juce::FontOptions (13.0f));
            addAndMakeVisible (*l);
        }
        note.setColour (juce::Label::textColourId, juce::Colour (0xff8e959c));
        note.setFont (juce::FontOptions (12.0f));
        note.setJustificationType (juce::Justification::topLeft);
        addAndMakeVisible (note);
        refreshKeys();
        setSize (560, 390);
        startTimerHz (30);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff24272b));
        g.setColour (juce::Colour (0xffe8ebef));
        g.setFont (juce::FontOptions (15.0f, juce::Font::bold));
        g.drawText ("CLICK TRACK", 16, 10, 300, 22, juce::Justification::centredLeft);
        g.setFont (juce::FontOptions (12.0f));
        g.setColour (juce::Colour (0xff8e959c));
        auto& ph = HostPlayHead::get();
        g.drawText ("Follows the session: " + juce::String (ph.bpm.load(), 1) + " BPM, " + juce::String (ph.numerator.load()) + "/"
                    + juce::String (ph.denominator.load()), getWidth() - 266, 10, 250, 22, juce::Justification::centredRight);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (16, 0);
        r.removeFromTop (40);
        auto row = [&r] (juce::Label& l, juce::Component& c)
        {
            auto line = r.removeFromTop (26);
            l.setBounds (line.removeFromLeft (120));
            c.setBounds (line);
            r.removeFromTop (6);
        };
        row (whenL, when);
        row (soundL, sound);
        row (levelL, level);
        row (accentL, accentLvl);
        row (subL, subdivide);
        row (subLvlL, subLvl);
        row (countL, countIn);
        row (outL, output);
        r.removeFromTop (4);
        auto line = r.removeFromTop (26);
        patternL.setBounds (line.removeFromLeft (120));
        reset.setBounds (line.removeFromRight (64));
        line.removeFromRight (8);
        const int beats = shownBeats();
        const int w = std::min (36, (line.getWidth() - 2 * (beats - 1)) / std::max (1, beats));
        for (int i = 0; i < mdaw::Metronome::kMaxBeats; ++i)
        {
            auto& k = keys[(size_t) i];
            k.setVisible (i < beats);
            if (i < beats) { k.setBounds (line.removeFromLeft (w)); line.removeFromLeft (2); }
        }
        r.removeFromTop (8);
        note.setBounds (r);
    }

private:
    mdaw::Metronome& click;
    juce::ComboBox when, sound, subdivide, countIn, output;
    juce::Slider level, accentLvl, subLvl;
    juce::TextButton reset { "Reset" };
    std::array<juce::TextButton, mdaw::Metronome::kMaxBeats> keys;
    juce::Label whenL { {}, "Click" }, soundL { {}, "Sound" }, levelL { {}, "Level" }, accentL { {}, "Accent" }, subL { {}, "Subdivision" },
                subLvlL { {}, "Subdivision level" }, countL { {}, "Count-in" }, outL { {}, "Output" }, patternL { {}, "Accents" };
    juce::Label note { {}, "The pattern has one key per beat of the bar (the time signature's top number). The count-in "
                           "accents its first beat. Start from a bar line for a seamless count-in. Stop during the count "
                           "cancels the take." };
    int beatsShown = 0;
    uint32_t seenCount = 0;
    int lit = -1, litFor = 0;

    static int shownBeats() { return std::clamp (HostPlayHead::get().numerator.load(), 1, mdaw::Metronome::kMaxBeats); }

    void changed() { if (onChange) onChange(); }

    void refreshKeys()
    {
        for (int i = 0; i < mdaw::Metronome::kMaxBeats; ++i)
        {
            auto& k = keys[(size_t) i];
            const int p = click.pattern[(size_t) i].load();
            const bool on = i == lit;
            k.setButtonText (p == mdaw::Metronome::accent ? juce::String (i + 1) + ">" : p == mdaw::Metronome::beat ? juce::String (i + 1) : "-");
            const auto base = p == mdaw::Metronome::accent ? juce::Colour (0xffc98a2b) : p == mdaw::Metronome::beat ? juce::Colour (0xff4a5058) : juce::Colour (0xff2a2d31);
            k.setColour (juce::TextButton::buttonColourId, on ? base.brighter (0.8f) : base);
            k.setColour (juce::TextButton::textColourOffId, p == mdaw::Metronome::none ? juce::Colour (0xff6b7178) : juce::Colours::white);
        }
    }

    void timerCallback() override
    {
        if (shownBeats() != beatsShown) { beatsShown = shownBeats(); resized(); repaint(); }
        const auto c = click.beatCount.load();
        if (c != seenCount) { seenCount = c; lit = click.lastBeat.load(); litFor = 4; refreshKeys(); }
        else if (litFor > 0 && --litFor == 0) { lit = -1; refreshKeys(); }
    }
};
