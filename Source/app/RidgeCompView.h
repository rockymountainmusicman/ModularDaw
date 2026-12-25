#pragma once

// Ridgeline 16's stereo bus compressor on screen: a slate-grey module with a VU meter of gain reduction, threshold,
// stepped ratio / attack / release, makeup and link knobs, and the IN, KNEE, THRUST and TYPE keys. Drawn as shapes
// every time, so it stays sharp at any size, under the Loupe and in its enlarged window. Same interface as
// BusCompView (refresh, onPopOut, idealHeight), so the main output takes either.
#include "StripView.h"
#include "engine/RidgeBusComp.h"

class RidgeCompView final : public juce::Component, private juce::Timer
{
public:
    using Comp = mdaw::RidgeBusComp;

    explicit RidgeCompView (Comp& c) : comp (c)
    {
        using namespace graphite;
        setLookAndFeel (&look());
        inSw = std::make_unique<Switch> ("IN", c.in, juce::Colour (0xffd8752f), "Bus compressor in");
        addAndMakeVisible (*inSw);
        thresh = std::make_unique<Knob> (c.threshDb, juce::Colour (0xffc9ccd0), -20, 10, 0, "Threshold");
        thresh->textFn = db;
        makeup = std::make_unique<Knob> (c.makeupDb, juce::Colour (0xffc9ccd0), 0, 20, 0, "Makeup gain");
        makeup->textFn = db;
        linkK = std::make_unique<Knob> (c.link, juce::Colour (0xff6f8a6a), 0, 1, 1, "Link: how much the two sides share their detection (100% = one gain for both)");
        linkK->textFn = [] (double v) { return juce::String (juce::roundToInt (v * 100)) + "%"; };
        mixK = std::make_unique<Knob> (c.mix, juce::Colour (0xffd8752f), 0, 1, 1, "Mix: the dry mix blended with the compressed one, for parallel compression (100% = all compressed)");
        mixK->textFn = [] (double v) { return juce::String (juce::roundToInt (v * 100)) + "%"; };
        for (auto* k : { thresh.get(), makeup.get(), linkK.get(), mixK.get() }) addAndMakeVisible (*k);

        auto stepped = [this] (juce::Slider& s, std::atomic<int>& v, int count, std::function<juce::String (int)> label, const juce::String& tip)
        {
            s.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            s.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
            s.setColour (juce::Slider::rotarySliderFillColourId, juce::Colour (0xff3d78c2));
            s.setRange (0, count - 1, 1);
            s.setValue (v.load(), juce::dontSendNotification);
            s.setTooltip (tip);
            s.setPopupDisplayEnabled (true, true, nullptr);
            s.textFromValueFunction = [label] (double x) { return label ((int) x); };
            s.onValueChange = [&s, &v] { v = (int) s.getValue(); };
            s.setMouseDragSensitivity (120);
            addAndMakeVisible (s);
        };
        stepped (ratio, c.ratio, Comp::kNumRatios, [] (int i) { return juce::String (Comp::kRatios[i], Comp::kRatios[i] < 2 ? 1 : 0) + ":1"; }, "Ratio");
        stepped (attack, c.attack, Comp::kNumAttacks, [] (int i) { return juce::String (Comp::kAttackMs[i], Comp::kAttackMs[i] < 1 ? 2 : 0) + " ms"; }, "Attack");
        stepped (release, c.release, Comp::kNumReleases, [] (int i) { return juce::String (Comp::kReleaseS[i], 2) + " s"; }, "Release");

        // three-way keys: click to step through
        auto key = [this] (juce::TextButton& b, const juce::String& tip, std::function<void()> click)
        {
            b.setTooltip (tip);
            b.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff2e3236));
            b.setColour (juce::TextButton::textColourOffId, juce::Colour (0xfff4f4ef));
            b.onClick = std::move (click);
            addAndMakeVisible (b);
        };
        key (kneeB, "Knee: hard, medium or soft (click to step)", [this] { comp.knee = (comp.knee.load() + 1) % 3; updateKeys(); });
        key (thrustB, "Thrust: the detector hears less low end (Medium, Loud), so the kick and bass don't pump the mix (click to step)",
             [this] { comp.thrust = (comp.thrust.load() + 1) % 3; updateKeys(); });
        key (typeB, "Type: New (feed-forward, tight and exact) or Old (feedback, smoother and rounder)",
             [this] { comp.feedback = ! comp.feedback.load(); updateKeys(); });
        updateKeys();

        popB.onClick = [this] { if (onPopOut) onPopOut(); };
        addAndMakeVisible (popB);
        startTimerHz (30);
    }
    ~RidgeCompView() override { setLookAndFeel (nullptr); }

    std::function<void()> onPopOut;
    std::function<void()> onSwap;   // never called: Ridgeline 16 has only this one (the main output's other panel swaps)
    void setPopOutTip (const juce::String& tip) { popB.setTooltip (tip); }
    void setPopOutShown (bool b) { popB.setVisible (b); }
    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (e.eventComponent == this && e.y < 20 && onPopOut) onPopOut();
    }

    static int idealHeight (int width) { return juce::jlimit (240, 340, juce::roundToInt ((float) width * 1.46f)); }

    void refresh() { syncControls(); updateKeys(); }

    void paint (juce::Graphics& g) override { drawPlate (g); drawNeedle (g); }

    void resized() override
    {
        cells.clear();
        const int ps = juce::jlimit (14, 24, getWidth() / 14);
        popB.setBounds (getWidth() - ps - 14, 2, ps, ps);
        auto r = getLocalBounds().reduced (8, 6);
        r.removeFromTop (16);
        r.removeFromBottom (12);
        meterBox = r.removeFromTop (juce::jlimit (50, 90, r.getHeight() * 27 / 100));
        r.removeFromTop (4);
        auto keys = r.removeFromBottom (20);
        keyCaps = r.removeFromBottom (10);
        const int kw = keys.getWidth() / 4;
        inSw->setBounds (keys.removeFromLeft (kw).reduced (2, 1));
        kneeB.setBounds (keys.removeFromLeft (kw).reduced (2, 1));
        thrustB.setBounds (keys.removeFromLeft (kw).reduced (2, 1));
        typeB.setBounds (keys.reduced (2, 1));
        r.removeFromBottom (4);
        const int rowH = r.getHeight() / 3;
        auto cell = [&] (juce::Rectangle<int> c, juce::Slider& k, const juce::String& name, juce::StringArray scale, bool stepped)
        {
            const int labelH = 10;
            auto inner = c.withTrimmedTop (labelH);
            const int kd = juce::jlimit (16, 44, std::min (inner.getWidth() - 40, inner.getHeight() - 24));
            const auto kb = juce::Rectangle<int> (kd, kd).withCentre ({ inner.getCentreX(), inner.getY() + kd / 2 + 7 });
            k.setBounds (kb);
            cells.push_back ({ c.removeFromTop (labelH), kb, name, scale, stepped });
        };
        auto r1 = r.removeFromTop (rowH), r2 = r.removeFromTop (rowH), r3 = r;
        cell (r1.removeFromLeft (r1.getWidth() / 2), *thresh, "THRESHOLD", { "-20", "-5", "+10" }, false);
        cell (r1, ratio, "RATIO", { "1.5", "2", "3", "4", "6", "10" }, true);
        cell (r2.removeFromLeft (r2.getWidth() / 2), attack, "ATTACK", { ".03", ".1", ".3", "1", "3", "10", "30" }, true);
        cell (r2, release, "RELEASE", { ".05", ".1", ".2", ".5", "1", "2" }, true);
        const int third = r3.getWidth() / 3;
        cell (r3.removeFromLeft (third), *makeup, "OUTPUT", { "0", "", "+20" }, false);
        cell (r3.removeFromLeft (third), *mixK, "MIX", { "DRY", "", "WET" }, false);
        cell (r3, *linkK, "LINK", { "IND", "", "100" }, false);
    }

private:
    struct Cell { juce::Rectangle<int> label, knob; juce::String name; juce::StringArray scale; bool stepped; };
    struct PopKey final : juce::Button
    {
        PopKey() : juce::Button ("Pop out") { setTooltip ("Open the bus compressor enlarged, in a window of its own"); }
        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            const auto b = getLocalBounds().toFloat().reduced (1.5f);
            g.setColour (juce::Colour (down ? 0xff3a3f45 : over ? 0xff343a40 : 0xff2e3236));
            g.fillRoundedRectangle (b, 2.5f);
            g.setColour (juce::Colour (0x88f4f4ef)); g.drawRoundedRectangle (b, 2.5f, 0.8f);
            const auto in = b.reduced (b.getWidth() * 0.24f);
            const float a = in.getWidth() * 0.42f, t = std::max (1.1f, b.getWidth() / 12.0f);
            g.setColour (juce::Colour (over ? 0xffffffff : 0xffd0d3d6));
            juce::Path p;
            p.startNewSubPath (in.getX(), in.getY() + a); p.lineTo (in.getX(), in.getY()); p.lineTo (in.getX() + a, in.getY());
            p.startNewSubPath (in.getRight() - a, in.getBottom()); p.lineTo (in.getRight(), in.getBottom()); p.lineTo (in.getRight(), in.getBottom() - a);
            p.startNewSubPath (in.getX(), in.getY()); p.lineTo (in.getX() + in.getWidth() * 0.4f, in.getY() + in.getHeight() * 0.4f);
            p.startNewSubPath (in.getRight(), in.getBottom()); p.lineTo (in.getRight() - in.getWidth() * 0.4f, in.getBottom() - in.getHeight() * 0.4f);
            g.strokePath (p, juce::PathStrokeType (t, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
    } popB;

    Comp& comp;
    std::unique_ptr<graphite::Switch> inSw;
    std::unique_ptr<graphite::Knob> thresh, makeup, linkK, mixK;
    juce::Slider ratio, attack, release;
    juce::TextButton kneeB, thrustB, typeB;
    juce::Rectangle<int> meterBox, keyCaps;
    std::vector<Cell> cells;
    float gr = 0;
    int ticks = 0;

    void updateKeys()
    {
        static const char* knees[] { "HARD", "MED", "SOFT" };
        static const char* thrusts[] { "NORM", "MED", "LOUD" };
        kneeB.setButtonText (knees[std::clamp (comp.knee.load(), 0, 2)]);
        thrustB.setButtonText (thrusts[std::clamp (comp.thrust.load(), 0, 2)]);
        typeB.setButtonText (comp.feedback.load() ? "OLD" : "NEW");
        thrustB.setColour (juce::TextButton::buttonColourId, comp.thrust.load() > 0 ? juce::Colour (0xff3d78c2) : juce::Colour (0xff2e3236));
        typeB.setColour (juce::TextButton::buttonColourId, comp.feedback.load() ? juce::Colour (0xff6f8a6a) : juce::Colour (0xff2e3236));
        repaint();
    }

    void syncControls()
    {
        auto follow = [] (juce::Slider& s, double v) { if (! s.isMouseButtonDown() && std::abs (s.getValue() - v) > 1.0e-4) s.setValue (v, juce::dontSendNotification); };
        follow (*thresh, comp.threshDb.load()); follow (*makeup, comp.makeupDb.load()); follow (*linkK, comp.link.load()); follow (*mixK, comp.mix.load());
        follow (ratio, comp.ratio.load()); follow (attack, comp.attack.load()); follow (release, comp.release.load());
        if (inSw->getToggleState() != comp.in.load()) inSw->setToggleState (comp.in.load(), juce::dontSendNotification);
    }

    juce::Rectangle<float> face() const { return meterBox.toFloat().reduced (5, 5).withTrimmedBottom ((float) meterBox.getHeight() * 0.16f); }
    juce::Point<float> pivot() const { const auto f = face(); return { f.getCentreX(), f.getBottom() + f.getHeight() * 0.55f }; }
    float needleLength() const { return face().getHeight() * 1.32f; }
    static float angleFor (float db) { return juce::jmap (juce::jlimit (0.0f, 20.0f, db), 0.0f, 20.0f, -0.72f, 0.72f); }

    void drawPlate (juce::Graphics& g)
    {
        const auto b = getLocalBounds().toFloat();
        // slate-grey panel with a fine grain, a darker band behind the meter, and four screws
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff5b6168), 0, 0, juce::Colour (0xff474c52), 0, b.getBottom(), false));
        g.fillRoundedRectangle (b.reduced (0.5f), 4.0f);
        juce::Random rnd (73);
        for (float yy = 1.5f; yy < b.getBottom() - 1; yy += 2.0f)
        {
            g.setColour (juce::Colours::white.withAlpha (0.01f + rnd.nextFloat() * 0.02f));
            g.fillRect (0.0f, yy, b.getWidth(), 0.5f);
        }
        g.setColour (juce::Colour (0xff22262a)); g.drawRoundedRectangle (b.reduced (0.5f), 4.0f, 1.0f);
        g.setColour (juce::Colour (0xff2e3236)); g.fillRect (b.withY (meterBox.getY() - 3.0f).withHeight (meterBox.getHeight() + 6.0f).reduced (3, 0));
        for (auto p : { juce::Point<float> (7, 7), { b.getRight() - 7, 7 }, { 7, b.getBottom() - 7 }, { b.getRight() - 7, b.getBottom() - 7 } })
        {
            g.setColour (juce::Colour (0xff2a2d31)); g.fillEllipse (p.x - 3, p.y - 3, 6, 6);
            g.setColour (juce::Colour (0xff9aa0a7)); g.drawEllipse (p.x - 3, p.y - 3, 6, 6, 0.8f);
            g.drawLine (p.x - 2, p.y, p.x + 2, p.y, 0.8f);
        }
        g.setColour (juce::Colour (0xfff4f4ef));
        g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
        g.drawText ("RIDGELINE BUS COMP", juce::Rectangle<float> (0, 3, b.getWidth(), 14), juce::Justification::centred);
        g.setFont (juce::FontOptions (7.5f, juce::Font::bold));
        g.setColour (juce::Colour (0xffd8752f));
        g.drawText ("STEREO DISCRETE COMPRESSOR", juce::Rectangle<float> (0, b.getBottom() - 16, b.getWidth(), 10), juce::Justification::centred);

        // the VU: black bezel, cream face, scale of gain reduction
        auto box = meterBox.toFloat();
        g.setColour (juce::Colour (0xff0d0e10)); g.fillRoundedRectangle (box, 3.0f);
        const auto f = face();
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xfff3ead0), f.getCentreX(), f.getY(), juce::Colour (0xffdccfa8), f.getCentreX(), f.getBottom(), false));
        g.fillRoundedRectangle (f, 2.0f);
        const auto pv = pivot();
        const float len = needleLength();
        g.setColour (juce::Colour (0xff1e1a14));
        g.setFont (juce::FontOptions (juce::jlimit (7.0f, 10.0f, f.getHeight() * 0.17f), juce::Font::bold));
        {
            juce::Graphics::ScopedSaveState keep (g);
            g.reduceClipRegion (f.toNearestInt());
            juce::Path arc;
            arc.addCentredArc (pv.x, pv.y, len * 0.86f, len * 0.86f, 0, angleFor (0), angleFor (20), true);
            g.strokePath (arc, juce::PathStrokeType (1.0f));
            for (int d = 0; d <= 20; d += 2)
            {
                const float a = angleFor ((float) d);
                const bool major = d % 4 == 0;
                const auto dir = juce::Point<float> (std::sin (a), -std::cos (a));
                g.drawLine ({ pv + dir * (len * 0.86f), pv + dir * (len * (major ? 0.93f : 0.9f)) }, major ? 1.2f : 0.8f);
                if (major) g.drawText (juce::String (d), juce::Rectangle<float> (20, 10).withCentre (pv + dir * len), juce::Justification::centred);
            }
            g.setFont (juce::FontOptions (juce::jlimit (6.0f, 8.0f, f.getHeight() * 0.13f)));
            g.drawText ("GAIN REDUCTION", juce::Rectangle<float> (f.getX(), pv.y - len * 0.62f, f.getWidth(), 10), juce::Justification::centred);
        }

        {   // the keys' names above them
            g.setColour (juce::Colour (0xffdfe2e5));
            g.setFont (juce::FontOptions (7.5f, juce::Font::bold));
            auto caps = keyCaps;
            const int kw = caps.getWidth() / 4;
            for (auto* t : { "", "KNEE", "THRUST", "TYPE" }) g.drawText (t, caps.removeFromLeft (kw), juce::Justification::centred);
        }
        for (auto& c : cells)
        {
            g.setColour (juce::Colour (0xfff4f4ef));
            g.setFont (juce::FontOptions (8.5f, juce::Font::bold));
            g.drawText (c.name, c.label, juce::Justification::centred);
            const auto kc = c.knob.toFloat().getCentre();
            const float rad = (float) c.knob.getWidth() * 0.5f;
            const float a0 = juce::MathConstants<float>::pi * -0.8f, a1 = juce::MathConstants<float>::pi * 0.8f;
            const int dots = c.stepped ? c.scale.size() : 11;
            g.setFont (juce::FontOptions (7.0f, juce::Font::bold));
            for (int k = 0; k < dots; ++k)
            {
                const float t = dots > 1 ? (float) k / (float) (dots - 1) : 0.0f;
                const float a = a0 + t * (a1 - a0);
                const auto dir = juce::Point<float> (std::sin (a), -std::cos (a));
                const auto dot = kc + dir * (rad + 4.0f);
                g.setColour (juce::Colour (0xfff4f4ef)); g.fillEllipse (dot.x - 1.1f, dot.y - 1.1f, 2.2f, 2.2f);
                juce::String text;
                if (c.stepped) text = c.scale[k];
                else if (k == 0) text = c.scale[0];
                else if (k == dots / 2) text = c.scale[1];
                else if (k == dots - 1) text = c.scale[2];
                if (text.isNotEmpty())
                {
                    g.setColour (juce::Colour (0xffdfe2e5));
                    g.drawText (text, juce::Rectangle<float> (24, 9).withCentre (kc + dir * (rad + 12.0f)), juce::Justification::centred);
                }
            }
        }
    }

    void drawNeedle (juce::Graphics& g)
    {
        const auto f = face();
        juce::Graphics::ScopedSaveState keep (g);
        g.reduceClipRegion (f.toNearestInt());
        const auto pv = pivot();
        const float a = angleFor (gr);
        const auto tip = pv + juce::Point<float> (std::sin (a), -std::cos (a)) * needleLength() * 0.95f;
        g.setColour (juce::Colour (0x30000000)); g.drawLine ({ pv.translated (1.5f, 1.5f), tip.translated (1.5f, 1.5f) }, 1.6f);
        g.setColour (juce::Colour (0xff121010)); g.drawLine ({ pv, tip }, 1.3f);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0x38ffffff), f.getX(), f.getY(), juce::Colours::transparentWhite, f.getX(), f.getCentreY(), false));
        g.fillRoundedRectangle (f.withHeight (f.getHeight() * 0.5f), 2.0f);
    }

    void timerCallback() override
    {
        const float now = comp.grDb.load(), before = gr;
        gr = now > gr ? gr + (now - gr) * 0.6f : gr + (now - gr) * 0.18f;
        if (std::abs (gr - before) > 0.005f) repaint (meterBox);
        if (++ticks % 8 == 0) { syncControls(); }
    }
};
