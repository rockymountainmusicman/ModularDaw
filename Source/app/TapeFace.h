#pragma once

// The face of the later tape machines, on the bar above the Reel: an enamelled 1930s radio front with the machine's name on
// a cream plate between its two reels. Nothing on it moves. It is drawn once and kept as a picture, so it costs nothing
// while the tape rolls.
#include <juce_gui_basics/juce_gui_basics.h>
#include "MdawAssets.h"
#include "TapeMachine.h"

class TapeFace final : public juce::Component
{
public:
    static constexpr int kHeight = 64, kPlate = 384;      // the bar, and how much of its left end the name and reels take
    static constexpr juce::uint32 kCream = 0xfff3e6c8, kInk = 0xff2a211a, kBrass = 0xffc99a45, kRed = 0xffd8432a;

    TapeFace()
    {
        setOpaque (true);
        setInterceptsMouseClicks (false, false);
        setBufferedToImage (true);
    }

    static bool has (int machine)
    {
        const auto& all = tape::models();
        return machine > 0 && machine < (int) all.size() && all[(size_t) machine].enamel != 0;
    }

    void show (int machine)
    {
        setVisible (has (machine));
        if (isVisible() && machine != shown) { shown = machine; repaint(); }
    }

    void paint (juce::Graphics& g) override
    {
        const auto& m = tape::models()[(size_t) shown];
        const juce::Colour enamel (m.enamel), cream (kCream), brass (kBrass), ink (kInk);
        const auto r = getLocalBounds().toFloat();
        g.setGradientFill (juce::ColourGradient (enamel.brighter (0.22f), 0.0f, 0.0f, enamel.darker (0.35f), 0.0f, r.getBottom(), false));
        g.fillRect (r);
        // speed lines along the enamel, and a brass edge
        g.setColour (cream.withAlpha (0.10f));
        for (float y : { 6.0f, 10.0f, 14.0f }) g.fillRect ((float) kPlate, y, r.getWidth(), 1.0f);
        g.setColour (brass);
        g.fillRect (0.0f, r.getBottom() - 2.0f, r.getWidth(), 2.0f);

        const float cy = 31.0f;
        reel (g, 36.0f, cy, 25.0f, enamel);
        reel (g, (float) kPlate - 36.0f, cy, 25.0f, enamel);

        // the plate steps down on each side, like the top of a skyscraper
        const juce::Rectangle<float> plate (76.0f, 7.0f, (float) kPlate - 152.0f, 48.0f);
        g.setColour (brass);
        g.fillRect (plate.expanded (0.0f, 2.0f));
        g.fillRect (plate.expanded (5.0f, -5.0f));
        g.setColour (cream);
        g.fillRect (plate.reduced (2.0f, 0.0f));
        g.fillRect (plate.expanded (3.0f, -7.0f));
        g.setColour (ink);
        g.setFont (title (24.0f));
        g.drawText (juce::String (m.name).toUpperCase(), plate.withHeight (31.0f).reduced (2.0f, 0.0f), juce::Justification::centred, false);
        g.setColour (enamel);
        g.fillRect (plate.getX() + 14.0f, 38.0f, plate.getWidth() - 28.0f, 1.5f);
        g.setColour (ink);
        g.setFont (text (11.0f));
        g.drawText (m.format, plate.withTrimmedTop (32.0f), juce::Justification::centred, false);
    }

private:
    int shown = 0;

    static juce::Font title (float size)
    {
        static const auto face = juce::Typeface::createSystemTypefaceFor (MdawAssets::Limelight_ttf, (size_t) MdawAssets::Limelight_ttfSize);
        return juce::Font (juce::FontOptions (face).withHeight (size));
    }
    static juce::Font text (float size)
    {
        static const auto face = juce::Typeface::createSystemTypefaceFor (MdawAssets::ZillaSlabBold_ttf, (size_t) MdawAssets::ZillaSlabBold_ttfSize);
        return juce::Font (juce::FontOptions (face).withHeight (size * 1.12f));
    }

    static void reel (juce::Graphics& g, float x, float y, float radius, juce::Colour enamel)
    {
        const auto disc = [&] (float r2, juce::Colour c) { g.setColour (c); g.fillEllipse (x - r2, y - r2, 2 * r2, 2 * r2); };
        disc (radius + 2.0f, juce::Colours::black.withAlpha (0.35f));
        disc (radius, juce::Colour (kBrass));
        disc (radius - 1.5f, juce::Colour (0xffd9d3c4));       // the aluminium flange
        disc (radius - 4.0f, juce::Colour (0xffb9b2a1));
        disc (radius - 5.0f, juce::Colour (0xff4a3022));       // tape on the hub, seen through the windows
        for (int i = 0; i < 3; ++i)
        {
            juce::Path arm;
            arm.addRectangle (x - 4.5f, y - radius + 3.0f, 9.0f, radius - 3.0f);
            g.setColour (juce::Colour (0xffd9d3c4));
            g.fillPath (arm, juce::AffineTransform::rotation (juce::MathConstants<float>::twoPi * (float) i / 3.0f, x, y));
        }
        disc (8.0f, juce::Colour (0xffd9d3c4));
        disc (6.0f, enamel);
        disc (2.0f, juce::Colour (kCream));
    }
};
