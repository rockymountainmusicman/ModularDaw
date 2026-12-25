#pragma once

// The tube desk's bus limiter on the main output: a bronze-grey plate in the manner of 1940s American studio gear, with a
// lit meter in a stepped surround, two large knobs, and three keys under pilot lamps. Everything is drawn as shapes, so
// it stays sharp in its own large window. It has the same handles as the other bus compressor views (refresh, onPopOut,
// idealHeight).
#include "StripView.h"
#include "UmbrellaLook.h"   // the period lettering
#include "engine/TubeLimiter.h"

class TubeLimiterView final : public juce::Component, private juce::Timer
{
public:
    explicit TubeLimiterView (mdaw::TubeLimiter& c) : comp (c)
    {
        setLookAndFeel (&graphite::look());
        const auto& th = graphite::theme (mdaw::GraphiteStrip::cumberland57);
        auto knob = [&] (std::unique_ptr<graphite::Knob>& k, std::atomic<float>& v, juce::Colour cap, double lo, double hi, double def, const juce::String& tip)
        {
            k = std::make_unique<graphite::Knob> (v, cap, lo, hi, def, tip);
            k->getProperties().set ("knob", knobart::cumberland);
            k->round = true;
            k->textFn = graphite::db;
            addAndMakeVisible (*k);
        };
        knob (input, c.inputDb, th.inputCap, -10, 20, 0, "Input: how hard the mix goes in. Turn it up to make the limiter work; there is no threshold control");
        knob (output, c.outputDb, th.hfCap, -20, 10, 0, "Output: the level after the limiter");
        knob (mixK, c.mix, th.panCap, 0, 1, 1, "Mix: the dry mix blended with the limited one (100% = all limited)");
        mixK->textFn = [] (double v) { return juce::String (juce::roundToInt (v * 100)) + "%"; };
        inKey.setTooltip ("In: the limiter works on the mix. Out, the mix passes through untouched");
        limitKey.setTooltip ("Limit: a firm limiter. Off: 2 to 1, the gentle way");
        dualKey.setTooltip ("Dual recovery: lets go slowly after long loud passages, quickly after a single peak. Off: always about a third of a second");
        for (auto* k : { &inKey, &limitKey, &dualKey }) addAndMakeVisible (k);
        popB.onClick = [this] { if (onPopOut) onPopOut(); };
        addAndMakeVisible (popB);
        startTimerHz (30);
    }
    ~TubeLimiterView() override { setLookAndFeel (nullptr); }

    std::function<void()> onPopOut;
    void setPopOutTip (const juce::String& tip) { popB.setTooltip (tip); }
    void setPopOutShown (bool b) { popB.setVisible (b); }
    void mouseDoubleClick (const juce::MouseEvent& e) override { if (e.eventComponent == this && e.y < 24 && onPopOut) onPopOut(); }
    static int idealHeight (int width) { return juce::jlimit (230, 330, juce::roundToInt ((float) width * 1.42f)); }

    // after an undo, or the other view, set the controls behind its back; never one under the mouse
    void refresh()
    {
        auto follow = [] (juce::Slider& s, double v) { if (! s.isMouseButtonDown() && std::abs (s.getValue() - v) > 1.0e-4) s.setValue (v, juce::dontSendNotification); };
        follow (*input, comp.inputDb.load()); follow (*output, comp.outputDb.load()); follow (*mixK, comp.mix.load());
        for (auto* k : { &inKey, &limitKey, &dualKey })
            if (k->getToggleState() != k->value.load()) k->setToggleState (k->value.load(), juce::dontSendNotification);
    }

    void resized() override
    {
        const float w = (float) getWidth(), h = (float) getHeight();
        unit = std::min (w / 200.0f, h / 284.0f);
        auto r = getLocalBounds().toFloat().reduced (9.0f * unit, 7.0f * unit);
        const auto px = [this] (float v) { return v * unit; };
        titleBox = r.removeFromTop (px (17));
        popB.setBounds (juce::Rectangle<float> (px (13), px (13)).withCentre ({ r.getRight() - px (8), titleBox.getCentreY() }).toNearestInt());
        r.removeFromTop (px (4));
        plate = r.removeFromBottom (px (13));
        const float keys = px (42);
        auto keyRow = r.removeFromBottom (keys);
        r.removeFromBottom (px (3));
        const float knobs = std::min (px (104), r.getHeight() * 0.56f);
        auto knobRow = r.removeFromBottom (knobs);
        meter = r.withTrimmedBottom (px (4)).withSizeKeepingCentre (std::min (r.getWidth(), r.getHeight() * 2.3f), r.getHeight() - px (4));

        labels.clear();
        auto place = [&] (graphite::Knob& k, float cx, float cy, float d, const juce::String& name, const juce::String& lo, const juce::String& hi)
        {
            k.setBounds (juce::Rectangle<float> (d, d).withCentre ({ cx, cy }).toNearestInt());
            labels.push_back ({ k.getBounds().toFloat(), name, lo, hi });
        };
        const float big = std::min (knobRow.getHeight() - px (32), knobRow.getWidth() * 0.32f), small = big * 0.60f;
        const float cy = knobRow.getY() + px (9) + big * 0.5f;
        place (*input, knobRow.getX() + big * 0.5f + px (9), cy, big, "INPUT", "-10", "+20");
        place (*output, knobRow.getRight() - big * 0.5f - px (9), cy, big, "OUTPUT", "-20", "+10");
        place (*mixK, knobRow.getCentreX(), knobRow.getBottom() - px (21) - small * 0.5f, small, "MIX", {}, {});
        const float kw = keyRow.getWidth() / 3.0f;
        for (auto* k : { &inKey, &limitKey, &dualKey }) k->setBounds (keyRow.removeFromLeft (kw).reduced (px (3), 0).toNearestInt());
        backdrop = {};
    }

    void paint (juce::Graphics& g) override
    {
        // the plate keeps still, so it is drawn once for each size and zoom
        const float scale = std::max (0.5f, g.getInternalContext().getPhysicalPixelScaleFactor());
        if (! backdrop.isValid() || std::abs (scale - backScale) > 0.01f)
        {
            backScale = scale;
            backdrop = juce::Image (juce::Image::ARGB, std::max (1, juce::roundToInt ((float) getWidth() * scale)),
                                    std::max (1, juce::roundToInt ((float) getHeight() * scale)), true, juce::SoftwareImageType());
            juce::Graphics b (backdrop);
            b.addTransform (juce::AffineTransform::scale (scale));
            drawPlate (b);
        }
        g.drawImage (backdrop, getLocalBounds().toFloat());
        drawNeedle (g);
    }

private:
    // a rocker with its name and a pilot lamp over it
    struct Key final : juce::Button
    {
        Key (const juce::String& n, std::atomic<bool>& v, juce::Colour c) : juce::Button (n), value (v), lamp (c)
        {
            setClickingTogglesState (true);
            setToggleState (v.load(), juce::dontSendNotification);
            onClick = [this] { value = getToggleState(); };
        }
        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            const auto b = getLocalBounds().toFloat();
            const float u = b.getHeight() / 42.0f;
            const bool on = getToggleState();
            const auto at = juce::Point<float> (b.getCentreX(), b.getY() + 7.5f * u);
            if (on)
            {
                juce::ColourGradient glow (lamp.withAlpha (0.65f), at.x, at.y, lamp.withAlpha (0.0f), at.x + 7.5f * u, at.y, true);
                g.setGradientFill (glow); g.fillEllipse (at.x - 7.5f * u, at.y - 7.5f * u, 15 * u, 15 * u);
            }
            g.setColour (juce::Colour (0xffb98d45)); g.fillEllipse (at.x - 5.4f * u, at.y - 5.4f * u, 10.8f * u, 10.8f * u);
            g.setColour (juce::Colour (0xff1a1511)); g.fillEllipse (at.x - 4.4f * u, at.y - 4.4f * u, 8.8f * u, 8.8f * u);
            const auto c = on ? lamp.brighter (0.5f) : lamp.darker (1.4f).withMultipliedSaturation (0.8f);
            g.setGradientFill (juce::ColourGradient (c.brighter (0.5f), at.x - 1.5f * u, at.y - 2 * u, c.darker (0.3f), at.x + 3 * u, at.y + 4 * u, true));
            g.fillEllipse (at.x - 3.6f * u, at.y - 3.6f * u, 7.2f * u, 7.2f * u);
            const auto k = juce::Rectangle<float> (b.getX() + 1, b.getY() + 17 * u, b.getWidth() - 2, 20 * u);
            g.setColour (juce::Colour (0xff15110d)); g.fillRoundedRectangle (k, 4 * u);
            const auto cap = k.reduced (2 * u).translated (0, down ? 0.8f * u : 0.0f);
            const juce::Colour ivory (over ? 0xfffaf0d4 : 0xfff0e4c4);
            g.setGradientFill (juce::ColourGradient (on ? ivory.darker (0.25f) : ivory, 0, cap.getY(), on ? ivory : ivory.darker (0.35f), 0, cap.getBottom(), false));
            g.fillRoundedRectangle (cap, 3 * u);
            g.setColour (juce::Colour (0xff2a211a)); g.setFont (umbrella::look::text (10.5f * u, true));
            g.drawFittedText (getName(), cap.toNearestInt(), juce::Justification::centred, 1, 0.7f);
        }
        std::atomic<bool>& value;
        juce::Colour lamp;
    };
    struct PopKey final : juce::Button
    {
        PopKey() : juce::Button ("Pop out") { setTooltip ("Open the limiter enlarged, in a window of its own"); }
        void paintButton (juce::Graphics& g, bool over, bool) override
        {
            const auto in = getLocalBounds().toFloat().reduced ((float) getWidth() * 0.2f);
            const float a = in.getWidth() * 0.45f;
            juce::Path p;
            p.startNewSubPath (in.getX(), in.getY() + a); p.lineTo (in.getX(), in.getY()); p.lineTo (in.getX() + a, in.getY());
            p.startNewSubPath (in.getRight() - a, in.getBottom()); p.lineTo (in.getRight(), in.getBottom()); p.lineTo (in.getRight(), in.getBottom() - a);
            g.setColour (juce::Colour (over ? 0xfffff3d0 : 0xffc79a4b));
            g.strokePath (p, juce::PathStrokeType (std::max (1.2f, (float) getWidth() / 11.0f)));
        }
    };

    void timerCallback() override
    {
        if (++ticks % 8 == 0) refresh();
        const float to = comp.running() ? comp.grDb.load() : 0.0f, before = gr;
        gr += (to - gr) * (to > gr ? 0.5f : 0.2f);
        if (std::abs (gr - before) > 0.01f || lit != comp.running()) { lit = comp.running(); repaint (meter.getSmallestIntegerContainer()); }
    }

    juce::Rectangle<float> glass() const { return meter.reduced (9 * unit, 8 * unit); }
    juce::Point<float> pivot() const { const auto f = glass(); return { f.getCentreX(), f.getBottom() + f.getHeight() * 0.34f }; }
    static float angleFor (float db) { return juce::jmap (juce::jlimit (0.0f, 20.0f, db), 0.0f, 20.0f, 0.80f, -0.80f); }   // rests at the right, falls to the left as it works

    void drawPlate (juce::Graphics& g) const
    {
        namespace look = umbrella::look;
        const auto& th = graphite::theme (mdaw::GraphiteStrip::cumberland57);
        const juce::Colour brass (0xffc79a4b);
        const auto b = getLocalBounds().toFloat().reduced (0.5f);
        g.setGradientFill (juce::ColourGradient (th.panelTop, 0, 0, th.panelBottom, 0, b.getBottom(), false));
        g.fillRoundedRectangle (b, 5 * unit);
        g.setColour (th.edge); g.drawRoundedRectangle (b, 5 * unit, 1.0f);
        g.setColour (brass.withAlpha (0.8f)); g.drawRoundedRectangle (b.reduced (3.5f * unit), 3.5f * unit, 0.9f * unit);
        g.setColour (brass.withAlpha (0.35f)); g.drawRoundedRectangle (b.reduced (5.5f * unit), 2.5f * unit, 0.6f * unit);

        g.setColour (juce::Colour (0xfff6ebcf));
        g.setFont (look::title (15.0f * unit));
        g.drawText ("Bus Limiter", titleBox, juce::Justification::centred);
        for (float side : { -1.0f, 1.0f })                 // three speed lines on each side of the name
            for (int k = 0; k < 3; ++k)
            {
                const float y = titleBox.getCentreY() + (float) (k - 1) * 3.0f * unit, x0 = titleBox.getCentreX() + side * 48 * unit;
                const float x1 = x0 + side * (k == 1 ? 26.0f : 20.0f) * unit;
                g.setColour (brass); g.drawLine (x0, y, x1, y, 0.9f * unit);
            }

        // the meter's surround steps back twice
        for (int k = 0; k < 3; ++k)
        {
            const auto s = meter.reduced ((float) k * 2.6f * unit);
            g.setColour (k == 1 ? brass.darker (0.15f) : juce::Colour (0xff1c1612)); g.fillRoundedRectangle (s, (6.0f - (float) k) * unit);
        }

        const float a0 = juce::MathConstants<float>::pi * 1.2f, a1 = juce::MathConstants<float>::pi * 2.8f;
        for (const auto& l : labels)
        {
            knobart::dropShadow (g, l.dial);
            knobart::scaleMarks (g, l.dial, th.ink, a0, a1, true);
            g.setColour (juce::Colour (0xfff6ebcf));
            g.setFont (look::text (10.0f * unit, true));
            g.drawText (l.name, juce::Rectangle<float> (l.dial.getCentreX() - 30 * unit, l.dial.getBottom() + 9 * unit, 60 * unit, 11 * unit), juce::Justification::centred);
            g.setFont (look::text (7.5f * unit, true));
            if (l.lo.isEmpty()) continue;
            g.drawText (l.lo, juce::Rectangle<float> (l.dial.getX() - 5 * unit, l.dial.getBottom() - 1 * unit, 22 * unit, 9 * unit), juce::Justification::centred);
            g.drawText (l.hi, juce::Rectangle<float> (l.dial.getRight() - 17 * unit, l.dial.getBottom() - 1 * unit, 22 * unit, 9 * unit), juce::Justification::centred);
        }
        g.setColour (juce::Colour (0xfff6ebcf).withAlpha (0.85f));
        g.setFont (look::text (7.8f * unit, true));
        g.drawText ("VARIABLE GAIN TUBE LIMITER", plate, juce::Justification::centred);
    }

    void drawNeedle (juce::Graphics& g) const
    {
        const auto f = glass();
        if (f.isEmpty()) return;
        juce::Graphics::ScopedSaveState keep (g);
        juce::Path window; window.addRoundedRectangle (f, 3 * unit);
        g.reduceClipRegion (window);
        // a lamp behind the card: lit while the limiter is in
        const juce::Colour in (lit ? 0xfffff0c2 : 0xffcfc2a0), out (lit ? 0xffe7b765 : 0xff9f9072);
        g.setGradientFill (juce::ColourGradient (in, f.getCentreX(), f.getBottom(), out, f.getX(), f.getY(), true));
        g.fillRect (f);
        const auto pv = pivot();
        const float len = pv.y - f.getY() - 3 * unit;
        const juce::Colour ink (0xff231b14);
        const float ring = len * 0.74f;
        juce::Path arc; arc.addCentredArc (pv.x, pv.y, ring, ring, 0, angleFor (20), angleFor (0), true);
        g.setColour (ink); g.strokePath (arc, juce::PathStrokeType (1.0f * unit));
        g.setFont (umbrella::look::text (7.6f * unit, true));
        for (int db = 0; db <= 20; db += db < 10 ? 1 : 2)
        {
            const float a = angleFor ((float) db);
            const juce::Point<float> d (std::sin (a), -std::cos (a));
            const bool major = db % 5 == 0;
            g.drawLine ({ pv + d * ring, pv + d * (ring + (major ? 5.5f : 3.2f) * unit) }, (major ? 1.1f : 0.7f) * unit);
            if (major) g.drawText (juce::String (db), juce::Rectangle<float> (18 * unit, 9 * unit).withCentre (pv + d * (ring + 10.5f * unit)), juce::Justification::centred);
        }
        g.setFont (umbrella::look::text (6.4f * unit, true));
        g.drawText ("DECIBELS", juce::Rectangle<float> (f.getX(), pv.y - ring + 11 * unit, f.getWidth(), 8 * unit), juce::Justification::centred);
        g.drawText ("GAIN REDUCTION", juce::Rectangle<float> (f.getX(), pv.y - ring + 19 * unit, f.getWidth(), 8 * unit), juce::Justification::centred);
        const float a = angleFor (gr);
        const juce::Point<float> d (std::sin (a), -std::cos (a));
        g.setColour (juce::Colour (0x40000000)); g.drawLine ({ pv + juce::Point<float> (1.5f * unit, 1.2f * unit), pv + d * (len * 0.92f) + juce::Point<float> (1.5f * unit, 1.2f * unit) }, 1.2f * unit);
        g.setColour (juce::Colour (0xff16100c)); g.drawLine ({ pv, pv + d * (len * 0.92f) }, 1.1f * unit);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0x38ffffff), f.getX(), f.getY(), juce::Colour (0x00ffffff), f.getCentreX(), f.getCentreY(), false));
        g.fillRect (f);
    }

    struct Label { juce::Rectangle<float> dial; juce::String name, lo, hi; };
    mdaw::TubeLimiter& comp;
    std::unique_ptr<graphite::Knob> input, output, mixK;
    Key inKey { "IN", comp.in, juce::Colour (0xff57b85f) }, limitKey { "LIMIT", comp.limit, juce::Colour (0xffd8402f) }, dualKey { "DUAL", comp.dual, juce::Colour (0xffe9a33a) };
    PopKey popB;
    juce::Rectangle<float> titleBox, meter, plate;
    std::vector<Label> labels;
    juce::Image backdrop;
    float backScale = 0, unit = 1, gr = 0;
    bool lit = false;
    int ticks = 0;
};
