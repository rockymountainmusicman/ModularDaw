#pragma once

// The welcome card the app opens with: start a new project, open one (the recent ones are listed with when they were
// last saved), the session and audio settings. In the paper-and-ink look of the uFx effect panels (Sand Plate,
// PreAmble): a light card, a serif title, quiet buttons. It sits over the dimmed console; Esc, Close or a click
// outside the card puts it away, and "Show at startup" can turn it off (welcome.txt in the app's data folder).

#include <juce_gui_basics/juce_gui_basics.h>
#include "Edition.h"

class Welcome final : public juce::Component
{
public:
    std::function<void()> onNew, onOpen, onSessionSettings, onAudioSettings, onClose;
    std::function<void (const juce::File&)> onOpenRecent;

    static juce::File settingFile() { return edition::dataFolder().getChildFile ("welcome.txt"); }
    static bool showAtStartup() { return settingFile().loadFileAsString().trim() != "off"; }

    explicit Welcome (const juce::StringArray& recentPaths)
    {
        setWantsKeyboardFocus (true);
        for (auto* b : { &newB, &openB, &sessionB, &audioB })
        {
            b->setColour (juce::TextButton::buttonColourId, juce::Colour (0xfff7f5f1));
            b->setColour (juce::TextButton::textColourOffId, ink);
            addAndMakeVisible (*b);
        }
        newB.onClick = [this] { run (onNew); };
        openB.onClick = [this] { run (onOpen); };
        sessionB.onClick = [this] { run (onSessionSettings); };
        audioB.onClick = [this] { run (onAudioSettings); };
        closeB.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff2f6fd0));
        closeB.setColour (juce::TextButton::textColourOffId, juce::Colours::white);
        closeB.onClick = [this] { run (onClose); };
        addAndMakeVisible (closeB);
        startupT.setToggleState (showAtStartup(), juce::dontSendNotification);
        startupT.setColour (juce::ToggleButton::textColourId, ink);
        startupT.setColour (juce::ToggleButton::tickColourId, ink);
        startupT.setColour (juce::ToggleButton::tickDisabledColourId, ink.withAlpha (0.5f));
        startupT.onClick = [this]
        {
            settingFile().getParentDirectory().createDirectory();
            settingFile().replaceWithText (startupT.getToggleState() ? "on" : "off");
        };
        addAndMakeVisible (startupT);

        for (auto& p : recentPaths)
        {
            const juce::File f (p);
            if (! f.existsAsFile() || recent.size() >= 8) continue;
            auto* b = recent.add (new Recent (f));
            b->onClick = [this, f] { auto cb = onOpenRecent; if (onClose) onClose(); if (cb) cb (f); };
            addAndMakeVisible (b);
        }
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colours::black.withAlpha (0.55f));
        const auto c = card().toFloat();
        g.setColour (juce::Colours::black.withAlpha (0.35f));
        g.fillRoundedRectangle (c.translated (0, 6), 10.0f);
        g.setColour (paper);
        g.fillRoundedRectangle (c, 10.0f);
        g.setColour (juce::Colour (0xffc9c4ba));
        g.drawRoundedRectangle (c.reduced (0.5f), 10.0f, 1.0f);

        auto r = card().reduced (34, 26);
        auto head = r.removeFromTop (64);
        g.setColour (ink);
        g.setFont (juce::Font (juce::FontOptions ("Georgia", 40.0f, juce::Font::plain)));
        g.drawText (edition::name(), head.removeFromLeft (head.getWidth() * 2 / 3), juce::Justification::bottomLeft);
        g.setFont (juce::Font (juce::FontOptions (15.0f)));
        g.setColour (ink.withAlpha (0.7f));
        g.drawText ("by Umberfield Audio", head, juce::Justification::bottomRight);
        r.removeFromTop (10);
        g.setColour (juce::Colour (0xffd8d3c9));
        g.fillRect (r.removeFromTop (1));

        auto body = r.withTrimmedTop (18);
        auto right = body.withTrimmedLeft (leftWidth + 30);
        g.setColour (ink);
        g.setFont (juce::Font (juce::FontOptions ("Georgia", 20.0f, juce::Font::plain)));
        g.drawText ("Start", body.withWidth (leftWidth).removeFromTop (26), juce::Justification::centredLeft);
        g.drawText ("Recent projects", right.removeFromTop (26), juce::Justification::centredLeft);
        if (recent.isEmpty())
        {
            g.setFont (juce::Font (juce::FontOptions (14.0f)));
            g.setColour (ink.withAlpha (0.6f));
            g.drawText ("None yet. Projects you save or open are listed here.", right.removeFromTop (40), juce::Justification::centredLeft);
        }
    }

    void resized() override
    {
        auto r = card().reduced (34, 26);
        r.removeFromTop (64 + 10 + 1 + 18 + 26 + 8);
        auto foot = r.removeFromBottom (34);
        closeB.setBounds (foot.removeFromRight (110));
        startupT.setBounds (foot.removeFromLeft (220));
        r.removeFromBottom (14);
        auto left = r.removeFromLeft (leftWidth);
        for (auto* b : { &newB, &openB, &sessionB, &audioB }) { b->setBounds (left.removeFromTop (40)); left.removeFromTop (10); }
        r.removeFromLeft (30);
        for (auto* b : recent) { b->setBounds (r.removeFromTop (44)); r.removeFromTop (4); }
    }

    void mouseUp (const juce::MouseEvent& e) override { if (! card().contains (e.getPosition())) run (onClose); }
    bool keyPressed (const juce::KeyPress& k) override
    {
        if (k == juce::KeyPress::escapeKey) { run (onClose); return true; }
        return false;
    }

private:
    const juce::Colour paper { 0xffeeebe5 }, ink { 0xff1f1d1a };
    static constexpr int leftWidth = 260;

    struct Recent final : juce::Button
    {
        explicit Recent (const juce::File& f) : juce::Button (f.getParentDirectory().getFileName()), file (f)
        {
            setTooltip (f.getFullPathName());
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }
        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            auto r = getLocalBounds().toFloat();
            g.setColour (juce::Colour (down ? 0xffdcd6ca : over ? 0xffe6e1d8 : 0xfff7f5f1));
            g.fillRoundedRectangle (r, 5.0f);
            g.setColour (juce::Colour (0xffd2ccc0));
            g.drawRoundedRectangle (r.reduced (0.5f), 5.0f, 1.0f);
            auto t = getLocalBounds().reduced (12, 4);
            g.setColour (juce::Colour (0xff1f1d1a));
            g.setFont (juce::Font (juce::FontOptions (15.0f, juce::Font::bold)));
            const auto when = file.getLastModificationTime();
            auto top = t.removeFromTop (t.getHeight() / 2 + 1);
            g.drawText (getName(), top.withTrimmedRight (150), juce::Justification::bottomLeft, true);
            g.setFont (juce::Font (juce::FontOptions (12.5f)));
            g.setColour (juce::Colour (0xff6b665e));
            g.drawText (when.formatted ("%b %d %Y, %I:%M %p"), top, juce::Justification::bottomRight);
            g.drawText (file.getParentDirectory().getParentDirectory().getFullPathName(), t, juce::Justification::topLeft, true);
        }
        juce::File file;
    };

    juce::TextButton newB { "New project" }, openB { "Open a project..." }, sessionB { "Session settings..." },
                     audioB { "Audio interface settings..." }, closeB { "Close" };
    juce::ToggleButton startupT { "Show this at startup" };
    juce::OwnedArray<Recent> recent;

    juce::Rectangle<int> card() const
    {
        const int w = std::min (getWidth() - 40, 900), h = std::min (getHeight() - 40, 560);
        return getLocalBounds().withSizeKeepingCentre (w, h);
    }

    // the card goes away first, then the choice runs (it may open a dialog of its own)
    void run (const std::function<void()>& f)
    {
        auto cb = f; auto close = onClose;
        if (close && &f != &onClose) close();
        if (cb) cb();
    }
};
