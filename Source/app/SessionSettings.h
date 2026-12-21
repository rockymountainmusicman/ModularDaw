#pragma once

// Session settings: one dialog for how the session runs and records, and which MIDI inputs it hears.
//   Audio      the interface in use, its sample rate and buffer size (Audio device... opens the full device page)
//   Recording  the format new takes are written in: 16-bit, 24-bit or 32-bit float WAV (saved with the session)
//   MIDI       every MIDI input with its own on / off, and whether a device plugged in later turns on by itself
// The sample rate and the recording format are saved in the session; the MIDI choices are kept for the app.
#include <juce_audio_utils/juce_audio_utils.h>
#include "TapeDeck.h"
#include "Edition.h"

// which MIDI inputs are off, and whether new ones turn on by themselves; kept in midi.xml in the app's folder
struct MidiPrefs
{
    juce::StringArray off;     // device identifiers turned off
    bool autoNew = true;

    static juce::File file() { return edition::dataFolder().getChildFile ("midi.xml"); }
    void load()
    {
        if (auto x = juce::XmlDocument::parse (file()))
        {
            autoNew = x->getBoolAttribute ("autoNew", true);
            off.clear();
            for (auto* e : x->getChildWithTagNameIterator ("Off")) off.add (e->getStringAttribute ("id"));
        }
    }
    void save() const
    {
        juce::XmlElement x ("Midi");
        x.setAttribute ("autoNew", autoNew);
        for (auto& id : off) x.createNewChildElement ("Off")->setAttribute ("id", id);
        file().getParentDirectory().createDirectory();
        x.writeTo (file());
    }
};

class SessionSettings final : public juce::Component, private juce::ChangeListener
{
public:
    std::function<void()> onAudioDevice;      // opens the full device page
    std::function<void()> onMidiChanged;      // apply the MIDI choices

    SessionSettings (juce::AudioDeviceManager& dm, TapeDeck& d, MidiPrefs& mp) : devices (dm), deck (d), midi (mp)
    {
        for (auto* l : { &audioHead, &recHead, &midiHead })
        {
            l->setFont (juce::FontOptions (13.0f, juce::Font::bold));
            l->setColour (juce::Label::textColourId, juce::Colour (0xffe0a070));
            addAndMakeVisible (*l);
        }
        for (auto* l : { &deviceLabel, &rateLabel, &bufferLabel, &bitsLabel, &recNote, &midiNote })
        {
            l->setColour (juce::Label::textColourId, juce::Colour (0xffd9dde2));
            addAndMakeVisible (*l);
        }
        recNote.setColour (juce::Label::textColourId, juce::Colour (0xff8a9099));
        midiNote.setColour (juce::Label::textColourId, juce::Colour (0xff8a9099));
        recNote.setFont (juce::FontOptions (11.0f));
        midiNote.setFont (juce::FontOptions (11.0f));

        rate.onChange = [this] { setRate(); };
        buffer.onChange = [this] { setBuffer(); };
        bits.addItem ("16-bit WAV", 16); bits.addItem ("24-bit WAV", 24); bits.addItem ("32-bit float WAV (the most headroom)", 32);
        bits.setSelectedId (deck.recordBits.load(), juce::dontSendNotification);
        bits.onChange = [this] { deck.recordBits = bits.getSelectedId(); };
        for (auto* c : { &rate, &buffer, &bits }) addAndMakeVisible (*c);

        deviceB.onClick = [this] { if (onAudioDevice) onAudioDevice(); };
        addAndMakeVisible (deviceB);

        autoNew.setButtonText ("Turn on MIDI devices plugged in later by themselves");
        autoNew.setToggleState (midi.autoNew, juce::dontSendNotification);
        autoNew.onClick = [this] { midi.autoNew = autoNew.getToggleState(); midi.save(); if (onMidiChanged) onMidiChanged(); };
        addAndMakeVisible (autoNew);
        midiView.setViewedComponent (&midiList, false);
        midiView.setScrollBarsShown (true, false);
        addAndMakeVisible (midiView);
        rescanB.onClick = [this] { buildMidi(); };
        addAndMakeVisible (rescanB);

        devices.addChangeListener (this);
        refreshAudio();
        buildMidi();
        setSize (560, 520);
    }
    ~SessionSettings() override { devices.removeChangeListener (this); }

    void paint (juce::Graphics& g) override { g.fillAll (juce::Colour (0xff24272b)); }

    void resized() override
    {
        auto r = getLocalBounds().reduced (16, 12);
        auto row = [&] (juce::Label& l, juce::Component& c)
        {
            auto line = r.removeFromTop (26);
            l.setBounds (line.removeFromLeft (130));
            c.setBounds (line.reduced (0, 1));
            r.removeFromTop (6);
        };
        audioHead.setBounds (r.removeFromTop (22));
        {
            auto line = r.removeFromTop (26);
            deviceB.setBounds (line.removeFromRight (130).reduced (0, 1));
            deviceLabel.setBounds (line);
            r.removeFromTop (6);
        }
        row (rateLabel, rate);
        row (bufferLabel, buffer);
        r.removeFromTop (8);
        recHead.setBounds (r.removeFromTop (22));
        row (bitsLabel, bits);
        recNote.setBounds (r.removeFromTop (30));
        r.removeFromTop (8);
        midiHead.setBounds (r.removeFromTop (22));
        autoNew.setBounds (r.removeFromTop (24));
        midiNote.setBounds (r.removeFromBottom (32));
        rescanB.setBounds (r.removeFromBottom (26).removeFromLeft (150).reduced (0, 2));
        r.removeFromBottom (4);
        midiView.setBounds (r);
        midiList.setSize (std::max (1, midiView.getWidth() - midiView.getScrollBarThickness()), std::max (24, (int) midiToggles.size() * 26));
        int y = 0;
        for (auto& t : midiToggles) { t->setBounds (4, y, midiList.getWidth() - 8, 24); y += 26; }
        if (noMidi.isVisible()) noMidi.setBounds (4, 0, midiList.getWidth() - 8, 24);
    }

private:
    juce::AudioDeviceManager& devices;
    TapeDeck& deck;
    MidiPrefs& midi;
    juce::Label audioHead { {}, "AUDIO" }, recHead { {}, "RECORDING" }, midiHead { {}, "MIDI INPUTS" };
    juce::Label deviceLabel, rateLabel { {}, "Sample rate" }, bufferLabel { {}, "Buffer size" }, bitsLabel { {}, "Record as" };
    juce::Label recNote { {}, "New takes are written in this format. Takes already recorded keep theirs. Bounces pick their own format in the Bounce menu." };
    juce::Label midiNote { {}, "Every input that is on plays the instrument tracks that are listening (\"Take notes from the keyboard\" in an instrument's menu), and records onto armed MIDI tracks." };
    juce::ComboBox rate, buffer, bits;
    juce::TextButton deviceB { "Audio device..." }, rescanB { "Look for devices again" };
    juce::ToggleButton autoNew;
    juce::Viewport midiView;
    juce::Component midiList;
    std::vector<std::unique_ptr<juce::ToggleButton>> midiToggles;
    juce::Label noMidi { {}, "No MIDI inputs found." };

    void changeListenerCallback (juce::ChangeBroadcaster*) override { refreshAudio(); }

    void refreshAudio()
    {
        auto* dev = devices.getCurrentAudioDevice();
        deviceLabel.setText (dev == nullptr ? juce::String ("No audio device is open")
                                            : devices.getCurrentAudioDeviceType() + ": " + dev->getName(), juce::dontSendNotification);
        rate.clear (juce::dontSendNotification);
        buffer.clear (juce::dontSendNotification);
        if (dev == nullptr) return;
        for (double sr : dev->getAvailableSampleRates())
            rate.addItem (juce::String (sr / 1000.0, sr == std::floor (sr / 1000.0) * 1000.0 ? 0 : 1) + " kHz", juce::roundToInt (sr));
        rate.setSelectedId (juce::roundToInt (dev->getCurrentSampleRate()), juce::dontSendNotification);
        for (int b : dev->getAvailableBufferSizes())
            buffer.addItem (juce::String (b) + " samples (" + juce::String (1000.0 * b / std::max (1.0, dev->getCurrentSampleRate()), 1) + " ms)", b);
        buffer.setSelectedId (dev->getCurrentBufferSizeSamples(), juce::dontSendNotification);
    }

    void setRate()
    {
        if (deck.isRecording()) { refreshAudio(); return; }
        auto setup = devices.getAudioDeviceSetup();
        setup.sampleRate = rate.getSelectedId();
        const auto err = devices.setAudioDeviceSetup (setup, true);
        if (err.isNotEmpty()) juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Sample rate", err);
        refreshAudio();
    }
    void setBuffer()
    {
        if (deck.isRecording()) { refreshAudio(); return; }
        auto setup = devices.getAudioDeviceSetup();
        setup.bufferSize = buffer.getSelectedId();
        const auto err = devices.setAudioDeviceSetup (setup, true);
        if (err.isNotEmpty()) juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Buffer size", err);
        refreshAudio();
    }

    void buildMidi()
    {
        for (auto& t : midiToggles) midiList.removeChildComponent (t.get());
        midiToggles.clear();
        const auto list = juce::MidiInput::getAvailableDevices();
        for (auto& d : list)
        {
            auto t = std::make_unique<juce::ToggleButton> (d.name);
            t->setToggleState (! midi.off.contains (d.identifier), juce::dontSendNotification);
            t->onClick = [this, id = d.identifier, b = t.get()]
            {
                if (b->getToggleState()) midi.off.removeString (id); else midi.off.addIfNotAlreadyThere (id);
                midi.save();
                if (onMidiChanged) onMidiChanged();
            };
            midiList.addAndMakeVisible (*t);
            midiToggles.push_back (std::move (t));
        }
        noMidi.setColour (juce::Label::textColourId, juce::Colour (0xff8a9099));
        midiList.addChildComponent (noMidi);
        noMidi.setVisible (list.isEmpty());
        resized();
    }
};
