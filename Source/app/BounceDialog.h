#pragma once
// The bounce prompt: what to bounce (the whole song or the loop / render area), the file type, bit depth, sample rate
// and channels (stereo interleaved, both sides summed to one mono file, or left and right as two mono files), and the
// 3-second tail. Above the button it says what would make the bounce silent or not what you hear: muted tracks, a
// master fader all the way down, an area with no takes in it. When NAMs are on their light version it says so, with a
// tick to go back to the full ones (LightNams.h).
#include <juce_gui_basics/juce_gui_basics.h>
#include "Render.h"

class BounceDialog final : public juce::Component
{
public:
    struct Choice { bool area = false; bool tail = true; BounceFormat format; bool fullNams = false; };
    std::function<void (const Choice&)> onBounce;
    std::function<void()> onCancel;

    // hasArea: a loop / render area is set; check: what it found, one per line (empty: nothing); lightNams: the warning
    // that NAMs are on their light version (empty: none are)
    BounceDialog (const Choice& start, bool hasArea, double sessionRate, std::function<juce::StringArray (bool area)> check, const juce::String& lightNams = {})
        : choice (start), rateNow (sessionRate), checker (std::move (check)), namH (lightNams.isEmpty() ? 0 : 92)
    {
        auto label = [this] (juce::Label& l, const juce::String& t) { l.setText (t, juce::dontSendNotification); l.setColour (juce::Label::textColourId, juce::Colour (0xffc9ced4)); addAndMakeVisible (l); };
        label (rangeL, "Bounce"); label (typeL, "File type"); label (bitsL, "Bit depth"); label (rateL, "Sample rate"); label (chanL, "Channels");
        range.addItem ("The whole song (start to the end of the last take or clip)", 1);
        range.addItem ("The loop / render area", 2);
        range.setItemEnabled (2, hasArea);
        range.setSelectedId (choice.area && hasArea ? 2 : 1, juce::dontSendNotification);
        type.addItem ("WAV", 1); type.addItem ("AIFF", 2); type.addItem ("FLAC (lossless, smaller)", 3); type.addItem ("MP3", 4);
        type.setSelectedId (choice.format.kind == BounceFormat::aiff24 ? 2 : choice.format.kind == BounceFormat::flac24 ? 3 : choice.format.kind == BounceFormat::mp3 ? 4 : 1, juce::dontSendNotification);
        bits.addItem ("16-bit (dithered)", 16); bits.addItem ("24-bit", 24); bits.addItem ("32-bit float", 32);
        rate.addItem ("The session's (" + juce::String (sessionRate / 1000.0, 1) + " kHz)", 1);
        rate.addItem ("44.1 kHz", 44100); rate.addItem ("48 kHz", 48000); rate.addItem ("88.2 kHz", 88200); rate.addItem ("96 kHz", 96000);
        rate.setSelectedId (choice.format.rate > 0 ? (int) choice.format.rate : 1, juce::dontSendNotification);
        chans.addItem ("Stereo (interleaved, one file)", 1);
        chans.addItem ("Mono (both sides summed into one file)", 2);
        chans.addItem ("Left and right (two mono files, name L and name R)", 3);
        chans.setSelectedId (choice.format.channels + 1, juce::dontSendNotification);
        kbps.addItem ("320 kbps", 320); kbps.addItem ("256 kbps", 256); kbps.addItem ("192 kbps", 192); kbps.addItem ("128 kbps", 128);
        kbps.setSelectedId (choice.format.mp3Kbps, juce::dontSendNotification);
        if (kbps.getSelectedId() == 0) kbps.setSelectedId (320, juce::dontSendNotification);
        for (auto* c : { &range, &type, &bits, &rate, &chans, &kbps }) { addAndMakeVisible (*c); c->onChange = [this] { update(); }; }
        // MP3 only: the details box (artist, title, genre, year, style)
        const juce::String tagNames[] = { "Artist", "Title", "Genre", "Year", "Style" };
        const juce::String tagNow[] = { choice.format.tags.artist, choice.format.tags.title, choice.format.tags.genre, choice.format.tags.year, choice.format.tags.style };
        for (int i = 0; i < 5; ++i)
        {
            label (tagL[i], tagNames[i]);
            tagE[i].setText (tagNow[i], false);
            tagE[i].setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xff1b1d21));
            tagE[i].setColour (juce::TextEditor::textColourId, juce::Colour (0xffe8ebef));
            addAndMakeVisible (tagE[i]);
        }
        tagE[3].setInputRestrictions (4, "0123456789");
        tagE[3].setTextToShowWhenEmpty ("such as 2026", juce::Colour (0xff6b7178));
        tagE[4].setTextToShowWhenEmpty ("such as '40s swing, live band", juce::Colour (0xff6b7178));
        tailB.setButtonText ("Add 3 seconds after the end (reverb and delay tails)");
        tailB.setToggleState (choice.tail, juce::dontSendNotification);
        tailB.setColour (juce::ToggleButton::textColourId, juce::Colour (0xffc9ced4));
        addAndMakeVisible (tailB);
        warn.setColour (juce::Label::textColourId, juce::Colour (0xffffc46b));
        warn.setJustificationType (juce::Justification::topLeft);
        addAndMakeVisible (warn);
        summary.setColour (juce::Label::textColourId, juce::Colour (0xff8e959d));
        addAndMakeVisible (summary);
        go.setButtonText ("Bounce...");
        cancel.setButtonText ("Cancel");
        go.onClick = [this] { read(); if (onBounce) onBounce (choice); };
        cancel.onClick = [this] { if (onCancel) onCancel(); };
        addAndMakeVisible (go); addAndMakeVisible (cancel);
        bits.setSelectedId (choice.format.bitsFor() == 32 ? 32 : choice.format.bitsFor(), juce::dontSendNotification);
        choice.fullNams = false;           // asked every time
        if (namH > 0)
        {
            namL.setText (lightNams, juce::dontSendNotification);
            namL.setColour (juce::Label::textColourId, juce::Colour (0xfff1e4c3));
            namL.setJustificationType (juce::Justification::centredLeft);
            namL.setMinimumHorizontalScale (0.8f);
            namB.setButtonText ("Go back to the full NAM now, for this bounce");
            namB.setColour (juce::ToggleButton::textColourId, juce::Colour (0xffffc46b));
            namB.setColour (juce::ToggleButton::tickColourId, juce::Colour (0xffffc46b));
            namB.setColour (juce::ToggleButton::tickDisabledColourId, juce::Colour (0xffc9a45c));
            addAndMakeVisible (namL); addAndMakeVisible (namB);
        }
        setSize (560, 420 + namH);
        update();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff24272b));
        if (namH == 0) return;
        const auto b = namBox.toFloat();   // a brass-edged notice
        g.setColour (juce::Colour (0xff33291b)); g.fillRoundedRectangle (b, 5.0f);
        g.setColour (juce::Colour (0xffc9a45c)); g.drawRoundedRectangle (b.reduced (0.75f), 5.0f, 1.5f);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (16, 14);
        auto row = [&] (juce::Label& l, juce::Component& c) { auto a = r.removeFromTop (28); l.setBounds (a.removeFromLeft (100)); c.setBounds (a); r.removeFromTop (8); };
        row (rangeL, range); row (typeL, type);
        { auto a = r.removeFromTop (28); bitsL.setBounds (a.removeFromLeft (100)); bits.setBounds (a.removeFromLeft (200)); a.removeFromLeft (8); kbps.setBounds (a.removeFromLeft (150)); r.removeFromTop (8); }
        row (rateL, rate); row (chanL, chans);
        if (choice.format.kind == BounceFormat::mp3)
            for (int i = 0; i < 5; ++i) { auto a = r.removeFromTop (24); tagL[i].setBounds (a.removeFromLeft (100)); tagE[i].setBounds (a); r.removeFromTop (5); }
        tailB.setBounds (r.removeFromTop (26)); r.removeFromTop (6);
        auto bottom = r.removeFromBottom (32);
        cancel.setBounds (bottom.removeFromRight (100)); bottom.removeFromRight (8); go.setBounds (bottom.removeFromRight (120));
        summary.setBounds (bottom);
        r.removeFromBottom (6);
        if (namH > 0)
        {
            namBox = r.removeFromBottom (namH - 6);
            auto n = namBox.reduced (8, 5);
            namB.setBounds (n.removeFromBottom (28)); namL.setBounds (n);
            r.removeFromBottom (6);
        }
        warn.setBounds (r);
    }

private:
    Choice choice;
    double rateNow;
    std::function<juce::StringArray (bool)> checker;
    int namH;                              // the light NAM notice's room, 0 without one
    juce::Rectangle<int> namBox;
    juce::Label namL;
    juce::ToggleButton namB;
    juce::Label rangeL, typeL, bitsL, rateL, chanL, warn, summary;
    juce::ComboBox range, type, bits, rate, chans, kbps;
    juce::ToggleButton tailB;
    juce::Label tagL[5];
    juce::TextEditor tagE[5];
    juce::TextButton go, cancel;

    void read()
    {
        choice.area = range.getSelectedId() == 2;
        choice.tail = tailB.getToggleState();
        choice.fullNams = namB.getToggleState();
        const int t = type.getSelectedId();
        choice.format.kind = t == 2 ? BounceFormat::aiff24 : t == 3 ? BounceFormat::flac24 : t == 4 ? BounceFormat::mp3 : BounceFormat::wav24;
        choice.format.bits = bits.getSelectedId() > 0 ? bits.getSelectedId() : 24;
        choice.format.rate = rate.getSelectedId() > 1 ? (double) rate.getSelectedId() : 0.0;
        choice.format.channels = juce::jlimit (0, 2, chans.getSelectedId() - 1);
        choice.format.mp3Kbps = kbps.getSelectedId() > 0 ? kbps.getSelectedId() : 320;
        auto& tg = choice.format.tags;
        tg.artist = tagE[0].getText(); tg.title = tagE[1].getText(); tg.genre = tagE[2].getText(); tg.year = tagE[3].getText(); tg.style = tagE[4].getText();
    }

    void update()
    {
        read();
        const bool mp3 = choice.format.kind == BounceFormat::mp3;
        bits.setVisible (! mp3); kbps.setVisible (mp3);
        for (int i = 0; i < 5; ++i) { tagL[i].setVisible (mp3); tagE[i].setVisible (mp3); }
        if (getHeight() > 0) setSize (560, 420 + namH + (mp3 ? 5 * 29 : 0));
        resized();
        bitsL.setText (mp3 ? "Bit rate" : "Bit depth", juce::dontSendNotification);
        bits.setItemEnabled (32, choice.format.isWav());   // AIFF and FLAC have no float
        if (! choice.format.isWav() && bits.getSelectedId() == 32) bits.setSelectedId (24, juce::dontSendNotification);
        for (int r : { 88200, 96000 }) rate.setItemEnabled (r, ! mp3);   // MP3 runs at 44.1 or 48 kHz
        read();
        summary.setText (choice.format.describe (rateNow), juce::dontSendNotification);
        const auto w = checker ? checker (choice.area) : juce::StringArray();
        warn.setText (w.joinIntoString ("\n"), juce::dontSendNotification);
    }
};
