#pragma once

// The splash screen: the opening screen with the Umberfield Audio logo (approved December 22), shown for a few seconds
// while the app opens. The picture leaves room for the app's own status line. A click or any key closes it sooner.
#include <juce_gui_basics/juce_gui_basics.h>
#include "MdawAssets.h"

class Splash final : public juce::Component, private juce::Timer
{
public:
    Splash()
    {
        auto art = [] (const char* data, int size) { return juce::ImageCache::getFromMemory (data, size); };
        switch (MDAW_EDITION)
        {
            case 2:  mdaw = art (MdawAssets::splashridgeline_jpg, MdawAssets::splashridgeline_jpgSize); break;
            case 3:  mdaw = art (MdawAssets::splashgraphite_jpg, MdawAssets::splashgraphite_jpgSize); break;   // the desks' own: the
            case 4:  mdaw = art (MdawAssets::splashalbion_jpg, MdawAssets::splashalbion_jpgSize); break;       // Modular DAW picture
            case 5:  mdaw = art (MdawAssets::splashnorthgate_jpg, MdawAssets::splashnorthgate_jpgSize); break; // with the desk's name
            case 6:  mdaw = art (MdawAssets::splashmarlow_jpg, MdawAssets::splashmarlow_jpgSize); break;
            default: mdaw = art (MdawAssets::splashmdaw_jpg, MdawAssets::splashmdaw_jpgSize); break;
        }
        setSize (760, 480);
        addToDesktop (juce::ComponentPeer::windowIsTemporary);
       #if JUCE_WINDOWS
        // On Windows the picture didn't draw at all (only the text, on the dark panel: Umberto, December 26), with
        // JUCE's Direct2D renderer on a window painted before the app's message loop runs. The splash paints with the
        // software renderer instead, which draws pictures the same on every graphics card. (MDAW_SPLASH_D2D=1 keeps
        // Direct2D, for comparing.)
        if (auto* peer = getPeer(); peer != nullptr && juce::SystemStats::getEnvironmentVariable ("MDAW_SPLASH_D2D", {}) != "1")
            peer->setCurrentRenderingEngine (0);
       #endif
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
        g.fillAll (juce::Colour (0xff1d2128));
        if (mdaw.isValid()) g.drawImage (mdaw, getLocalBounds().toFloat(), juce::RectanglePlacement::stretchToFit);
        // the status line where the picture leaves room for it (its centre, at this size)
        const int cx = edition::ridgeline ? 548 : 532, cy = edition::ridgeline ? 280 : 294;
        g.setColour (juce::Colour (0xffe6dcc4));
        g.setFont (juce::FontOptions (juce::Font::getDefaultSerifFontName(), 15.0f, juce::Font::plain));
        g.drawText ("Opening the studio...", juce::Rectangle<int> (cx - 150, cy - 10, 300, 20), juce::Justification::centred);
        g.setColour (juce::Colour (0xff9a9486));
        g.setFont (juce::FontOptions (juce::Font::getDefaultSerifFontName(), 11.5f, juce::Font::plain));
        g.drawText ("Version " MDAW_VERSION, juce::Rectangle<int> (cx - 150, cy + 12, 300, 16), juce::Justification::centred);
    }

    // paints it on the screen at once, before the app goes on to build the console
    void drawNow()
    {
        repaint();
        if (auto* peer = getPeer()) peer->performAnyPendingRepaintsNow();
    }
    // the console is built: the splash's few seconds start now (it stays up for as long as the building takes)
    void ready() { isReady = true; repaint(); }

    void mouseDown (const juce::MouseEvent&) override { if (isReady) close(); }
    bool keyPressed (const juce::KeyPress&) override { if (isReady) close(); return true; }

    void close()
    {
        if (closing) return;
        closing = true;
        stopTimer();
        setVisible (false);
        if (onGone) juce::MessageManager::callAsync (onGone);
    }

private:
    juce::Image mdaw;
    juce::uint32 started = 0;
    bool closing = false, isReady = false;

    void timerCallback() override
    {
        if (! isReady) { toFront (false); return; }
        if (started == 0) { started = juce::Time::getMillisecondCounter(); toFront (false); repaint(); return; }
        const auto t = juce::Time::getMillisecondCounter() - started;
        if (t > kShowMs) setAlpha (juce::jmax (0.0f, 1.0f - (float) (t - kShowMs) / (float) kFadeMs));
        if (t > kShowMs + kFadeMs) close();
    }
};
