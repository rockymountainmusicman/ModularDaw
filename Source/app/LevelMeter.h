#pragma once

// The main-out meter: a stereo LED ladder in a black faceplate, in the manner of a studio's dedicated meter panel.
// Each side is a column of segments, green to -12 dBFS, amber to -3 and red to 0, lit to the peak level (instant
// attack, falls back at 24 dB a second). A brighter segment marks the highest peak of the last 1.5 s, and the clip LED
// above each column latches on any sample at or over 0 dBFS. The readout under the columns is the highest peak since the
// last reset. Click the meter to clear the clip LEDs and the readout.
#include <juce_gui_basics/juce_gui_basics.h>
#include "engine/ConsoleModules.h"
#include "engine/SafetyLimiter.h"

#include <array>
#include <cmath>

class MainOutMeter final : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    explicit MainOutMeter (mdaw::MasterFader& m) : master (m)
    {
        setTooltip ("Main out, dBFS peak. The bright segment holds the last peak for 1.5 s; the red LED on top "
                    "latches on a clip. Click to reset.");
        for (int i = 0; i < kSegments; ++i) segColour[(size_t) i] = ledColour (segDb (i));
        startTimerHz (50);
    }

    void mouseDown (const juce::MouseEvent&) override
    {
        for (auto& s : side) { s.clip = false; s.maxDb = -120.0f; }
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();

        // faceplate: black anodised, a soft top-down sheen, a hairline bevel
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff26282c), r.getX(), r.getY(),
                                                 juce::Colour (0xff111214), r.getX(), r.getBottom(), false));
        g.fillRoundedRectangle (r, 5.0f);
        g.setColour (juce::Colours::white.withAlpha (0.07f));
        g.drawRoundedRectangle (r.reduced (0.5f), 5.0f, 1.0f);
        g.setColour (juce::Colours::black.withAlpha (0.6f));
        g.drawRoundedRectangle (r.reduced (1.5f), 4.0f, 1.0f);

        // panel screws
        for (auto y : { r.getY() + 8.0f, r.getBottom() - 8.0f }) drawScrew (g, { r.getCentreX(), y });

        g.setColour (juce::Colour (0xff9aa0a8));
        g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
        g.drawText ("L", colL.withHeight (12.0f).translated (0.0f, -36.0f), juce::Justification::centred);
        g.drawText ("R", colR.withHeight (12.0f).translated (0.0f, -36.0f), juce::Justification::centred);

        // the window the LEDs sit behind: smoked glass
        auto window = colL.getUnion (colR).expanded (4.0f, 4.0f).withTop (colL.getY() - 20.0f);
        g.setColour (juce::Colour (0xff050506));
        g.fillRoundedRectangle (window, 3.0f);
        g.setColour (juce::Colours::black);
        g.drawRoundedRectangle (window, 3.0f, 1.2f);

        drawScale (g);
        drawColumn (g, colL, side[0]);
        drawColumn (g, colR, side[1]);

        // peak readout and the legend
        g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
        const float mx = std::max (side[0].maxDb, side[1].maxDb);
        g.setColour (mx >= 0.0f ? juce::Colour (0xffff4a3a) : juce::Colour (0xff7dff4a));
        g.drawText (mx <= -90.0f ? juce::String ("-inf") : juce::String (mx, 1), readout, juce::Justification::centred);
        g.setColour (juce::Colour (0xff6c727a));
        g.setFont (juce::FontOptions (9.0f));
        g.drawText ("MAIN OUT", legend, juce::Justification::centred);
    }

    void resized() override
    {
        auto r = getLocalBounds().toFloat().reduced (6.0f, 0.0f);
        r.removeFromTop (16.0f + 40.0f);                      // screw, L / R, clip LEDs
        legend = r.removeFromBottom (16.0f + 12.0f).removeFromTop (12.0f);
        readout = r.removeFromBottom (18.0f);
        r.removeFromBottom (8.0f);
        const float colW = std::max (8.0f, (r.getWidth() - 22.0f) * 0.5f);
        colL = r.removeFromLeft (colW);
        colR = r.removeFromRight (colW);
        scale = r;
    }

private:
    struct Side
    {
        float barDb = -120.0f, holdDb = -120.0f, maxDb = -120.0f;
        double holdUntil = 0.0;
        bool clip = false;
    };

    static constexpr float kTop = 3.0f, kBottom = -60.0f;
    static constexpr int kSegments = 60;

    mdaw::MasterFader& master;
    std::array<Side, 2> side;
    juce::Rectangle<float> colL, colR, scale, readout, legend;
    std::array<juce::Colour, kSegments> segColour;
    double lastTick = juce::Time::getMillisecondCounterHiRes();

    // dB to 0 .. 1 up the column: more room near the top, where the mix lives
    static float norm (float db)
    {
        db = juce::jlimit (kBottom, kTop, db);
        if (db >= -12.0f) return 0.55f + 0.45f * (db + 12.0f) / (kTop + 12.0f);
        if (db >= -30.0f) return 0.25f + 0.30f * (db + 30.0f) / 18.0f;
        return 0.25f * (db - kBottom) / (-30.0f - kBottom);
    }
    static float segDb (int i)   // the level at which segment i (from the bottom) lights
    {
        const float t = (float) (i + 1) / (float) kSegments;
        float lo = kBottom, hi = kTop;   // invert norm by bisection (once, in the constructor)
        for (int k = 0; k < 24; ++k) { const float m = 0.5f * (lo + hi); (norm (m) < t ? lo : hi) = m; }
        return 0.5f * (lo + hi);
    }
    static juce::Colour ledColour (float db)
    {
        if (db > 0.0f)   return juce::Colour (0xffff2418);
        if (db > -3.0f)  return juce::Colour (0xffff3b2a);
        if (db > -12.0f) return juce::Colour (0xffffb21a);
        return juce::Colour (0xff86ff2e);
    }

    void timerCallback() override
    {
        const double now = juce::Time::getMillisecondCounterHiRes();
        const float dt = (float) juce::jlimit (0.0, 0.2, (now - lastTick) * 0.001);
        lastTick = now;
        const float pk[2] = { master.holdL.exchange (0.0f), master.holdR.exchange (0.0f) };
        bool changed = false;
        for (int c = 0; c < 2; ++c)
        {
            auto& s = side[(size_t) c];
            const float db = pk[c] > 1.0e-6f ? 20.0f * std::log10 (pk[c]) : -120.0f;
            const float before = s.barDb, beforeHold = s.holdDb;
            s.barDb = std::max (db, s.barDb - 24.0f * dt);
            if (db >= s.holdDb || now > s.holdUntil) { s.holdDb = db; s.holdUntil = now + 1500.0; }
            if (db > s.maxDb) { s.maxDb = db; changed = true; }
            if (pk[c] >= 1.0f && ! s.clip) { s.clip = true; changed = true; }
            if (std::abs (before - s.barDb) > 0.05f || beforeHold != s.holdDb) changed = true;
        }
        if (changed) repaint();
    }

    void drawColumn (juce::Graphics& g, juce::Rectangle<float> col, const Side& s) const
    {
        const float pitch = col.getHeight() / (float) kSegments, h = std::max (1.5f, pitch * 0.58f);
        const int lit = (int) std::floor (norm (s.barDb) * (float) kSegments + 0.0001f) - (s.barDb <= kBottom ? 1 : 0);
        const int hold = s.holdDb > kBottom ? juce::jlimit (0, kSegments - 1, (int) std::ceil (norm (s.holdDb) * (float) kSegments) - 1) : -1;
        for (int i = 0; i < kSegments; ++i)
        {
            const float y = col.getBottom() - (float) (i + 1) * pitch + (pitch - h) * 0.5f;
            juce::Rectangle<float> seg (col.getX(), y, col.getWidth(), h);
            const auto c = segColour[(size_t) i];
            const bool on = i < lit || i == hold;
            if (on)
            {
                g.setColour (c.withAlpha (0.22f));                    // glow
                g.fillRoundedRectangle (seg.expanded (2.0f, 1.5f), 2.5f);
                g.setGradientFill (juce::ColourGradient (c.brighter (i == hold ? 0.6f : 0.25f), seg.getCentreX(), seg.getY(),
                                                         c, seg.getCentreX(), seg.getBottom(), false));
                g.fillRoundedRectangle (seg, 1.0f);
            }
            else
            {
                g.setColour (c.withMultipliedBrightness (0.16f).withMultipliedSaturation (0.7f));   // an unlit LED still shows its tint
                g.fillRoundedRectangle (seg, 1.0f);
            }
        }

        // clip LED
        auto led = juce::Rectangle<float> (col.getCentreX() - 4.5f, col.getY() - 15.0f, 9.0f, 9.0f);
        const auto red = juce::Colour (0xffff2418);
        if (s.clip)
        {
            g.setColour (red.withAlpha (0.3f)); g.fillEllipse (led.expanded (3.0f));
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xffffb0a0), led.getCentreX() - 1.5f, led.getCentreY() - 1.5f,
                                                     red, led.getRight(), led.getBottom(), true));
        }
        else g.setColour (red.withMultipliedBrightness (0.22f));
        g.fillEllipse (led);
    }

    void drawScale (juce::Graphics& g) const
    {
        g.setFont (juce::FontOptions (8.5f));
        const float pitch = colL.getHeight() / (float) kSegments;
        for (float db : { 3.0f, 0.0f, -3.0f, -6.0f, -9.0f, -12.0f, -18.0f, -24.0f, -30.0f, -40.0f, -50.0f, -60.0f })
        {
            const float y = colL.getBottom() - norm (db) * colL.getHeight() + pitch * 0.5f;
            g.setColour (db >= 0.0f ? juce::Colour (0xffd8604e) : juce::Colour (0xffa8aeb6));
            const auto label = db > 0.0f ? "+" + juce::String ((int) db) : juce::String ((int) std::abs (db));
            g.drawText (label, juce::Rectangle<float> (scale.getX(), y - 5.0f, scale.getWidth(), 10.0f), juce::Justification::centred);
        }
    }

    static void drawScrew (juce::Graphics& g, juce::Point<float> c)
    {
        auto s = juce::Rectangle<float> (7.0f, 7.0f).withCentre (c);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff6a6e74), s.getX(), s.getY(), juce::Colour (0xff1c1d20), s.getRight(), s.getBottom(), false));
        g.fillEllipse (s);
        g.setColour (juce::Colours::black.withAlpha (0.7f));
        g.drawLine (s.getX() + 1.5f, c.y, s.getRight() - 1.5f, c.y, 1.0f);
    }
};


// The safety limiter's lamp under the master fader: SAFETY lit amber while it is on, with how many dB it is taking off
// right now (held for a moment so the eye can catch it). Click to switch it off or on; right-click for the ceiling.
class SafetyLamp final : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    explicit SafetyLamp (mdaw::SafetyLimiter& l) : lim (l)
    {
        setTooltip ("Safety limiter, last on the main out: nothing goes past the ceiling. It does nothing until a peak "
                    "would go over. The number is how much it is taking off. Click to switch it off or on, right-click for the ceiling.");
        startTimerHz (20);
    }

    std::function<void()> onChange;

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
        {
            juce::PopupMenu m;
            m.addSectionHeader ("Safety limiter ceiling");
            for (int i = 0; i < 3; ++i)
                m.addItem (juce::String (mdaw::SafetyLimiter::kCeilings[i], 1) + " dBFS", true, lim.ceiling.load() == i,
                           [this, i] { lim.ceiling = i; if (onChange) onChange(); repaint(); });
            m.addSeparator();
            m.addItem ("On", true, lim.on.load(), [this] { lim.on = ! lim.on.load(); if (onChange) onChange(); repaint(); });
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this));
            return;
        }
        lim.on = ! lim.on.load();
        if (onChange) onChange();
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (0.5f);
        const bool on = lim.on.load();
        g.setColour (juce::Colour (0xff1a1b1e));
        g.fillRoundedRectangle (r, 4.0f);
        g.setColour (juce::Colour (on ? 0xffb08a3c : 0xff4a4c50));
        g.drawRoundedRectangle (r, 4.0f, 1.0f);
        auto lamp = r.removeFromLeft (r.getHeight()).reduced (r.getHeight() * 0.3f);
        const juce::Colour lit = shown > 0.05f ? juce::Colour (0xffff7a2a) : juce::Colour (0xfff2b33a);
        g.setColour (on ? lit : juce::Colour (0xff3a3c40));
        g.fillEllipse (lamp);
        g.setColour (juce::Colour (on ? 0xffe8dcc0 : 0xff7a7c80));
        g.setFont (juce::FontOptions (juce::Font::getDefaultSerifFontName(), 11.5f, juce::Font::bold));
        const juce::String t = ! on ? "SAFETY OFF" : shown > 0.05f ? "SAFETY -" + juce::String (shown, 1) : "SAFETY";
        g.drawText (t, r.reduced (2, 0), juce::Justification::centredLeft);
    }

private:
    mdaw::SafetyLimiter& lim;
    float shown = 0.0f;
    juce::uint32 heldUntil = 0;

    void timerCallback() override
    {
        const float gr = lim.grDb.load();
        const auto now = juce::Time::getMillisecondCounter();
        float next = shown;
        if (gr >= shown) { next = gr; heldUntil = now + 800; }
        else if (now > heldUntil) next = std::max (gr, shown - 0.5f);
        if (std::abs (next - shown) > 0.01f) { shown = next; repaint(); }
    }
};
