#pragma once

// A small transport for the editor windows (the waveform editor and the piano roll), so they can be played without
// going back to the main window: play from the top (the start of the take or clip, or of the loop when Loop is on),
// Play, Stop, Loop and the song clock. The owner fills in what each button does and what the clock shows; the
// buttons light up as the main transport's do.

#include <juce_gui_basics/juce_gui_basics.h>

class MiniTransport final : public juce::Component, private juce::Timer
{
public:
    std::function<void()> onTop, onPlay, onStop, onLoop;
    std::function<bool()> isRolling, isLooping;
    std::function<juce::String()> clockText;

    MiniTransport()
    {
        auto add = [this] (juce::TextButton& b, const juce::String& tip, std::function<void()>* f)
        {
            b.setTooltip (tip);
            b.onClick = [f] { if (*f) (*f)(); };
            addAndMakeVisible (b);
        };
        add (topB, "Play from the top: the start of the loop when Loop is on, otherwise the start of what is being edited", &onTop);
        add (playB, "Play (Space)", &onPlay);
        add (stopB, "Stop (Space)", &onStop);
        add (loopB, "Loop", &onLoop);
        playB.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff3e8f4f));
        loopB.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff3fb8d9));
        loopB.setColour (juce::TextButton::textColourOnId, juce::Colours::black);
        clock.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 14.0f, juce::Font::bold));
        clock.setColour (juce::Label::textColourId, juce::Colour (0xff9fe0a8));
        clock.setColour (juce::Label::backgroundColourId, juce::Colour (0xff0d0f11));
        clock.setJustificationType (juce::Justification::centred);
        clock.setInterceptsMouseClicks (false, false);
        addAndMakeVisible (clock);
        startTimerHz (15);
    }

    static constexpr int kWidth = 40 + 52 + 52 + 52 + 190 + 4 * 4;

    void setLoopTooltip (const juce::String& t) { loopB.setTooltip (t); }
    void setPlayTooltip (const juce::String& t) { playB.setTooltip (t); }

    void resized() override
    {
        auto r = getLocalBounds();
        auto put = [&r] (juce::Component& c, int w) { c.setBounds (r.removeFromLeft (w)); r.removeFromLeft (4); };
        put (topB, 40); put (playB, 52); put (stopB, 52); put (loopB, 52);
        clock.setBounds (r);
    }

private:
    juce::TextButton topB { "|<" }, playB { "Play" }, stopB { "Stop" }, loopB { "Loop" };
    juce::Label clock;

    void timerCallback() override
    {
        if (! isShowing()) return;
        const bool rolling = isRolling && isRolling(), looping = isLooping && isLooping();
        if (playB.getToggleState() != rolling) playB.setToggleState (rolling, juce::dontSendNotification);
        if (loopB.getToggleState() != looping) loopB.setToggleState (looping, juce::dontSendNotification);
        if (clockText) { const auto t = clockText(); if (t != clock.getText()) clock.setText (t, juce::dontSendNotification); }
    }
};
