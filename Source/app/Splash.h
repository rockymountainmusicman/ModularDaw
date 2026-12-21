#pragma once

// The splash screen: the Modular DAW logo with the uFx Audio logo, shown for a few seconds while the app opens. A click
// or any key closes it sooner.
#include <juce_gui_basics/juce_gui_basics.h>
#include "MdawAssets.h"

class Splash final : public juce::Component, private juce::Timer
{
public:
    Splash()
    {
        mdaw = edition::ridgeline ? juce::ImageCache::getFromMemory (MdawAssets::splashridgeline_jpg, MdawAssets::splashridgeline_jpgSize)
                                   : juce::ImageCache::getFromMemory (MdawAssets::splashmdaw_jpg, MdawAssets::splashmdaw_jpgSize);
        ufx = juce::ImageCache::getFromMemory (MdawAssets::splashufx_jpg, MdawAssets::splashufx_jpgSize);
        setSize (760, 480);
        addToDesktop (juce::ComponentPeer::windowIsTemporary);
        centreWithSize (getWidth(), getHeight());
        setAlwaysOnTop (true);
        setVisible (true);
        toFront (false);
        startTimerHz (30);   // the clock starts at the first tick, once the main window is built and the splash has shown
    }

    std::function<void()> onGone;
    static constexpr juce::uint32 kShowMs = 2800, kFadeMs = 400;

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff04080f));
        const auto b = getLocalBounds().toFloat();
        g.setColour (juce::Colour (0xffb87333)); g.drawRect (b, 1.5f);
        if (mdaw.isValid()) g.drawImage (mdaw, { 10, 0, 480, 480 }, juce::RectanglePlacement::centred);
        if (ufx.isValid()) g.drawImage (ufx, { 470, 70, 270, 270 }, juce::RectanglePlacement::centred);
        g.setColour (juce::Colour (0xff8e959d));
        g.setFont (juce::FontOptions (13.0f));
        g.drawText ("Version " MDAW_VERSION, juce::Rectangle<int> (470, 350, 270, 20), juce::Justification::centred);
        g.drawText ("Opening the studio...", juce::Rectangle<int> (470, 372, 270, 20), juce::Justification::centred);
    }

    void mouseDown (const juce::MouseEvent&) override { close(); }
    bool keyPressed (const juce::KeyPress&) override { close(); return true; }

    void close()
    {
        if (closing) return;
        closing = true;
        stopTimer();
        setVisible (false);
        if (onGone) juce::MessageManager::callAsync (onGone);
    }

private:
    juce::Image mdaw, ufx;
    juce::uint32 started = 0;
    bool closing = false;

    void timerCallback() override
    {
        if (started == 0) { started = juce::Time::getMillisecondCounter(); toFront (false); return; }
        const auto t = juce::Time::getMillisecondCounter() - started;
        if (t > kShowMs) setAlpha (juce::jmax (0.0f, 1.0f - (float) (t - kShowMs) / (float) kFadeMs));
        if (t > kShowMs + kFadeMs) close();
    }
};
