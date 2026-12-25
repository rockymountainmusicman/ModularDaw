#pragma once

// The period bus compressors on screen, and the main output's panel that shows the one the desk in use carries:
//   Marlow 73, Hartwell 80   the diode-bridge limiter-compressor (DiodeBusComp.h), with its '69 / '78 TYPE key
//   Albion A                 the FET bus limiter (FetBusComp.h)
//   Northgate 12             the Zener bus limiter (ZenerBusComp.h)
//   Cumberland 57            the tube bus limiter (TubeLimiter.h, drawn in TubeLimiterView.h)
//   Evenlode 95              its wide-band bus compressor (NineBusComp.h)
//   Ridgeline 16             its US-style bus compressor (RidgeBusComp.h, the same one its own program has)
//   Graphite E               the stereo bus compressor (BusCompView, StripView.h)
// A session mixed with the stereo bus compressor in keeps showing (and hearing) it on any desk, so old mixes stay
// as they were; switch it out and the desk's own one comes up. In the '30s and '40s look of the house: hammertone
// enamel, a cream meter in a brass bezel, Bakelite knobs and engraved capitals. Drawn as shapes, sharp at any size.
#include "StripView.h"
#include "RidgeCompView.h"
#include "TubeLimiterView.h"
#include "Console.h"
#include "engine/DiodeBusComp.h"
#include "engine/FetBusComp.h"
#include "engine/ZenerBusComp.h"
#include "engine/NineBusComp.h"

namespace periodcomp
{
    struct Palette
    {
        juce::Colour enamel, enamelDark, ink, engrave, bezel, accent;
        int knobStyle;
        juce::Colour knobCap;
    };

    // the part both share: the plate, the meter, the knobs with their scales, the keys along the bottom
    class View : public juce::Component, private juce::Timer
    {
    public:
        View (std::atomic<float>& meter, Palette p, juce::String titleText, juce::String plateText)
            : gr (meter), pal (p), title (std::move (titleText)), plate (std::move (plateText))
        {
            setLookAndFeel (&graphite::look());
            popB.setTooltip ("Open the bus compressor enlarged, in a window of its own");
            popB.onClick = [this] { if (onPopOut) onPopOut(); };
            addAndMakeVisible (popB);
            startTimerHz (30);
        }
        ~View() override { setLookAndFeel (nullptr); }

        std::function<void()> onPopOut;
        void setPopOutTip (const juce::String& tip) { popB.setTooltip (tip); }
        void setPopOutShown (bool b) { popB.setVisible (b); }
        void mouseDoubleClick (const juce::MouseEvent& e) override { if (e.eventComponent == this && e.y < 20 && onPopOut) onPopOut(); }
        virtual void refresh() = 0;

        void paint (juce::Graphics& g) override { drawPlate (g); drawNeedle (g); }

        void resized() override
        {
            cells.clear();
            const int ps = juce::jlimit (14, 24, getWidth() / 14);
            popB.setBounds (getWidth() - ps - 14, 2, ps, ps);
            auto r = getLocalBounds().reduced (8, 6);
            r.removeFromTop (16);
            r.removeFromBottom (12);
            meterBox = r.removeFromTop (juce::jlimit (50, 92, r.getHeight() * 28 / 100));
            r.removeFromTop (4);
            auto keyRow = r.removeFromBottom (20);
            keyCaps = r.removeFromBottom (10);
            if (! keys.empty())
            {
                const int kw = keyRow.getWidth() / (int) keys.size();
                for (auto* k : keys) k->setBounds (keyRow.removeFromLeft (kw).reduced (3, 1));
            }
            r.removeFromBottom (2);
            const int rowH = r.getHeight() / std::max (1, (int) rows.size());
            for (auto& row : rows)
            {
                auto band = r.removeFromTop (rowH);
                const int w = band.getWidth() / std::max (1, (int) row.size());
                for (auto& spec : row)
                {
                    auto c = band.removeFromLeft (w);
                    const int labelH = 10;
                    auto inner = c.withTrimmedTop (labelH);
                    const int kd = juce::jlimit (16, 44, std::min (inner.getWidth() - 40, inner.getHeight() - 27));   // room for the scale above and below it
                    const auto kb = juce::Rectangle<int> (kd, kd).withCentre ({ inner.getCentreX(), inner.getY() + kd / 2 + 17 });
                    spec.knob->setBounds (kb);
                    cells.push_back ({ c.withHeight (labelH), kb, spec.name, spec.scale, spec.stepped });
                }
            }
        }

        static int idealHeight (int width) { return juce::jlimit (270, 390, juce::roundToInt ((float) width * 1.78f)); }

    protected:
        struct Spec { juce::Slider* knob; juce::String name; juce::StringArray scale; bool stepped; };
        std::vector<std::vector<Spec>> rows;
        std::vector<juce::Button*> keys;
        std::vector<juce::String> keyNames;

        void styleKnob (juce::Slider& k)
        {
            k.getProperties().set ("knob", pal.knobStyle);
            k.setColour (juce::Slider::rotarySliderFillColourId, pal.knobCap);
            addAndMakeVisible (k);
        }
        void stepped (juce::Slider& s, std::atomic<int>& v, int count, std::function<juce::String (int)> label, const juce::String& tip)
        {
            s.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            s.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
            s.setRange (0, count - 1, 1);
            s.setValue (v.load(), juce::dontSendNotification);
            s.setTooltip (tip);
            s.setPopupDisplayEnabled (true, true, nullptr);
            s.textFromValueFunction = [label] (double x) { return label ((int) x); };
            s.onValueChange = [&s, &v] { v = (int) s.getValue(); };
            s.setMouseDragSensitivity (120);
            styleKnob (s);
        }
        void key (juce::TextButton& b, const juce::String& caption, const juce::String& tip)
        {
            b.setTooltip (tip);
            b.setColour (juce::TextButton::buttonColourId, pal.enamelDark.darker (0.5f));
            b.setColour (juce::TextButton::buttonOnColourId, pal.accent);
            b.setColour (juce::TextButton::textColourOffId, pal.engrave);
            b.setColour (juce::TextButton::textColourOnId, juce::Colour (0xff1a140c));
            addAndMakeVisible (b);
            keys.push_back (&b);
            keyNames.push_back (caption);
        }
        static void follow (juce::Slider& s, double v)
        {
            if (! s.isMouseButtonDown() && std::abs (s.getValue() - v) > 1.0e-4) s.setValue (v, juce::dontSendNotification);
        }
        virtual void syncControls() = 0;

    private:
        struct Cell { juce::Rectangle<int> label, knob; juce::String name; juce::StringArray scale; bool stepped; };
        struct PopKey final : juce::Button
        {
            PopKey() : juce::Button ("Pop out") {}
            void paintButton (juce::Graphics& g, bool over, bool down) override
            {
                const auto b = getLocalBounds().toFloat().reduced (1.5f);
                g.setColour (juce::Colour (down ? 0xff4a3f2c : over ? 0xff3d3426 : 0xff2c261c));
                g.fillRoundedRectangle (b, 2.5f);
                g.setColour (juce::Colour (0x88c9a25a)); g.drawRoundedRectangle (b, 2.5f, 0.8f);
                const auto in = b.reduced (b.getWidth() * 0.24f);
                const float a = in.getWidth() * 0.42f, t = std::max (1.1f, b.getWidth() / 12.0f);
                g.setColour (juce::Colour (over ? 0xfff6ead0 : 0xffcfc3a6));
                juce::Path p;
                p.startNewSubPath (in.getX(), in.getY() + a); p.lineTo (in.getX(), in.getY()); p.lineTo (in.getX() + a, in.getY());
                p.startNewSubPath (in.getRight() - a, in.getBottom()); p.lineTo (in.getRight(), in.getBottom()); p.lineTo (in.getRight(), in.getBottom() - a);
                p.startNewSubPath (in.getX(), in.getY()); p.lineTo (in.getX() + in.getWidth() * 0.4f, in.getY() + in.getHeight() * 0.4f);
                p.startNewSubPath (in.getRight(), in.getBottom()); p.lineTo (in.getRight() - in.getWidth() * 0.4f, in.getBottom() - in.getHeight() * 0.4f);
                g.strokePath (p, juce::PathStrokeType (t, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
        } popB;

        std::atomic<float>& gr;
        Palette pal;
        juce::String title, plate;
        juce::Rectangle<int> meterBox, keyCaps;
        std::vector<Cell> cells;
        float shown = 0;
        int ticks = 0;

        juce::Rectangle<float> face() const { return meterBox.toFloat().reduced (7, 6).withTrimmedBottom ((float) meterBox.getHeight() * 0.14f); }
        juce::Point<float> pivot() const { const auto f = face(); return { f.getCentreX(), f.getBottom() + f.getHeight() * 0.55f }; }
        float needleLength() const { return face().getHeight() * 1.32f; }
        static float angleFor (float db) { return juce::jmap (juce::jlimit (0.0f, 20.0f, db), 0.0f, 20.0f, -0.72f, 0.72f); }

        static juce::Font engraved (float h) { return juce::FontOptions ("Georgia", h, juce::Font::bold); }

        void drawPlate (juce::Graphics& g)
        {
            const auto b = getLocalBounds().toFloat();
            // hammertone enamel: a soft gradient with a fine mottle, as shapes
            g.setGradientFill (juce::ColourGradient (pal.enamel, 0, 0, pal.enamelDark, 0, b.getHeight(), false));
            g.fillRoundedRectangle (b.reduced (0.5f), 5.0f);
            juce::Random rnd (73);
            for (int k = 0; k < (int) (b.getWidth() * b.getHeight() / 60.0f); ++k)
            {
                const float x = rnd.nextFloat() * b.getWidth(), y = rnd.nextFloat() * b.getHeight(), s = 1.0f + rnd.nextFloat() * 2.2f;
                g.setColour ((rnd.nextBool() ? juce::Colours::white : juce::Colours::black).withAlpha (0.025f + rnd.nextFloat() * 0.03f));
                g.fillEllipse (x, y, s, s);
            }
            g.setColour (juce::Colour (0xff0b0906)); g.drawRoundedRectangle (b.reduced (0.5f), 5.0f, 1.0f);
            // a double engraved border and four slotted screws
            g.setColour (pal.engrave.withAlpha (0.45f)); g.drawRoundedRectangle (b.reduced (4.0f).withTrimmedTop (12), 3.0f, 0.8f);
            g.setColour (pal.engrave.withAlpha (0.2f)); g.drawRoundedRectangle (b.reduced (6.0f).withTrimmedTop (14), 2.0f, 0.6f);
            for (auto p : { juce::Point<float> (7, 7), { b.getRight() - 7, 7 }, { 7, b.getBottom() - 7 }, { b.getRight() - 7, b.getBottom() - 7 } })
            {
                g.setGradientFill (juce::ColourGradient (pal.bezel.brighter (0.4f), p.x - 3, p.y - 3, pal.bezel.darker (0.6f), p.x + 3, p.y + 3, false));
                g.fillEllipse (p.x - 3, p.y - 3, 6, 6);
                g.setColour (juce::Colour (0xaa1a140c)); g.drawLine (p.x - 2.2f, p.y + 1.0f, p.x + 2.2f, p.y - 1.0f, 0.9f);
            }
            g.setColour (pal.engrave);
            g.setFont (engraved (11.5f));
            g.drawText (title, juce::Rectangle<float> (0, 3, b.getWidth(), 14), juce::Justification::centred);
            g.setFont (engraved (7.5f));
            g.setColour (pal.engrave.withAlpha (0.8f));
            g.drawText (plate, juce::Rectangle<float> (0, b.getBottom() - 16, b.getWidth(), 10), juce::Justification::centred);

            // the meter: a brass bezel, a cream face with its scale, glass
            auto box = meterBox.toFloat();
            g.setGradientFill (juce::ColourGradient (pal.bezel.brighter (0.35f), box.getX(), box.getY(), pal.bezel.darker (0.55f), box.getRight(), box.getBottom(), false));
            g.fillRoundedRectangle (box, 5.0f);
            g.setColour (juce::Colour (0xff120e08)); g.fillRoundedRectangle (box.reduced (3.0f), 3.5f);
            const auto f = face();
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xfff5e9c8), f.getCentreX(), f.getY(), juce::Colour (0xffdcc898), f.getCentreX(), f.getBottom(), false));
            g.fillRoundedRectangle (f, 2.0f);
            const auto pv = pivot();
            const float len = needleLength();
            {
                juce::Graphics::ScopedSaveState keep (g);
                g.reduceClipRegion (f.toNearestInt());
                g.setColour (juce::Colour (0xff2a2016));
                juce::Path arc;
                arc.addCentredArc (pv.x, pv.y, len * 0.86f, len * 0.86f, 0, angleFor (0), angleFor (20), true);
                g.strokePath (arc, juce::PathStrokeType (1.0f));
                g.setColour (juce::Colour (0xffa8321e));   // the red sector past 10 dB
                juce::Path red;
                red.addCentredArc (pv.x, pv.y, len * 0.88f, len * 0.88f, 0, angleFor (10), angleFor (20), true);
                g.strokePath (red, juce::PathStrokeType (2.2f));
                g.setFont (juce::FontOptions ("Georgia", juce::jlimit (7.0f, 10.0f, f.getHeight() * 0.17f), juce::Font::bold));
                for (int d = 0; d <= 20; d += 2)
                {
                    const float a = angleFor ((float) d);
                    const bool major = d % 4 == 0;
                    const auto dir = juce::Point<float> (std::sin (a), -std::cos (a));
                    g.setColour (juce::Colour (0xff2a2016));
                    g.drawLine ({ pv + dir * (len * 0.86f), pv + dir * (len * (major ? 0.93f : 0.9f)) }, major ? 1.2f : 0.8f);
                    if (major) g.drawText (juce::String (d), juce::Rectangle<float> (20, 10).withCentre (pv + dir * len), juce::Justification::centred);
                }
                g.setFont (juce::FontOptions ("Georgia", juce::jlimit (6.0f, 8.0f, f.getHeight() * 0.13f), juce::Font::italic));
                g.drawText ("Gain Reduction", juce::Rectangle<float> (f.getX(), pv.y - len * 0.62f, f.getWidth(), 10), juce::Justification::centred);
            }

            // knob names and their scales
            for (auto& c : cells)
            {
                g.setColour (pal.engrave);
                g.setFont (engraved (8.0f));
                g.drawText (c.name, c.label, juce::Justification::centred);
                const auto kc = c.knob.toFloat().getCentre();
                const float rad = (float) c.knob.getWidth() * 0.5f;
                const float a0 = juce::MathConstants<float>::pi * -0.8f, a1 = juce::MathConstants<float>::pi * 0.8f;
                const int dots = c.stepped ? c.scale.size() : 11;
                g.setFont (engraved (7.0f));
                for (int k = 0; k < dots; ++k)
                {
                    const float t = dots > 1 ? (float) k / (float) (dots - 1) : 0.0f;
                    const auto dir = juce::Point<float> (std::sin (a0 + t * (a1 - a0)), -std::cos (a0 + t * (a1 - a0)));
                    const auto dot = kc + dir * (rad + 4.0f);
                    g.setColour (pal.engrave.withAlpha (0.9f)); g.fillEllipse (dot.x - 1.1f, dot.y - 1.1f, 2.2f, 2.2f);
                    juce::String text;
                    if (c.stepped) text = c.scale[k];
                    else if (k == 0) text = c.scale[0];
                    else if (k == dots / 2) text = c.scale[1];
                    else if (k == dots - 1) text = c.scale[2];
                    if (text.isNotEmpty())
                    {
                        g.setColour (pal.engrave.withAlpha (0.8f));
                        g.drawText (text, juce::Rectangle<float> (26, 9).withCentre (kc + dir * (rad + 12.0f)), juce::Justification::centred);
                    }
                }
            }
            // the keys' names above them
            if (! keys.empty())
            {
                g.setFont (engraved (7.0f));
                g.setColour (pal.engrave.withAlpha (0.85f));
                auto caps = keyCaps.toFloat();
                const float kw = caps.getWidth() / (float) keys.size();
                for (auto& n : keyNames) g.drawText (n, caps.removeFromLeft (kw), juce::Justification::centred);
            }
        }

        void drawNeedle (juce::Graphics& g)
        {
            const auto f = face();
            juce::Graphics::ScopedSaveState keep (g);
            g.reduceClipRegion (f.toNearestInt());
            const auto pv = pivot();
            const float a = angleFor (shown);
            const auto tip = pv + juce::Point<float> (std::sin (a), -std::cos (a)) * needleLength() * 0.95f;
            g.setColour (juce::Colour (0x30000000)); g.drawLine ({ pv.translated (1.5f, 1.5f), tip.translated (1.5f, 1.5f) }, 1.6f);
            g.setColour (juce::Colour (0xff15100a)); g.drawLine ({ pv, tip }, 1.3f);
            g.setGradientFill (juce::ColourGradient (juce::Colour (0x40ffffff), f.getX(), f.getY(), juce::Colours::transparentWhite, f.getX(), f.getCentreY(), false));
            g.fillRoundedRectangle (f.withHeight (f.getHeight() * 0.5f), 2.0f);
        }

        void timerCallback() override
        {
            const float now = gr.load(), before = shown;
            shown = now > shown ? shown + (now - shown) * 0.6f : shown + (now - shown) * 0.18f;
            if (std::abs (shown - before) > 0.005f) repaint (meterBox);
            if (++ticks % 8 == 0) syncControls();
        }
    };

    // the earlier British limiter-compressor's colours: a warm grey-green enamel, brass, cream engraving
    inline Palette diodePalette() { return { juce::Colour (0xff4d5148), juce::Colour (0xff33362f), juce::Colour (0xff1a140c), juce::Colour (0xffece0c0), juce::Colour (0xffb08a48), juce::Colour (0xffe0a84a), knobart::marlow, juce::Colour (0xff8c2a22) }; }
    // the FET limiter's: a deep burgundy-brown enamel with brass
    // the Zener limiter's: a studio grey-blue enamel, aluminium and black knobs
    inline Palette zenerPalette() { return { juce::Colour (0xff4f5a62), juce::Colour (0xff343c42), juce::Colour (0xff1a140c), juce::Colour (0xffeae6da), juce::Colour (0xffa9adb0), juce::Colour (0xffe6c35a), knobart::northgate, juce::Colour (0xff1c1c1e) }; }
    inline Palette fetPalette() { return { juce::Colour (0xff4a2f2a), juce::Colour (0xff2e1d1a), juce::Colour (0xff1a140c), juce::Colour (0xfff0e2c2), juce::Colour (0xffb8924c), juce::Colour (0xffe8c070), knobart::albion, juce::Colour (0xff2b2b2e) }; }
    // the wide-band desk's: bottle-green enamel, nickel and ivory
    inline Palette ninePalette() { return { juce::Colour (0xff2f5a50), juce::Colour (0xff1a3630), juce::Colour (0xff0b1512), juce::Colour (0xfff3ecd6), juce::Colour (0xffb4bcb6), juce::Colour (0xffe6b85a), knobart::evenlode, juce::Colour (0xffb5342a) }; }
}

class DiodeCompView final : public periodcomp::View
{
public:
    using Comp = mdaw::DiodeBusComp;
    explicit DiodeCompView (Comp& c)
        : View (c.grDb, periodcomp::diodePalette(), "LIMITER  COMPRESSOR", juce::String (juce::CharPointer_UTF8 ("DIODE BRIDGE  \xc2\xb7  UMBERFIELD"))), comp (c)
    {
        using namespace graphite;
        thresh = std::make_unique<Knob> (c.threshDb, juce::Colour(), -20, 10, 0, "Compress threshold");
        thresh->textFn = db;
        limit = std::make_unique<Knob> (c.limitDb, juce::Colour(), 4.0, (double) Comp::kLimitOff, (double) Comp::kLimitOff,
                                        "Limit level: a fast limiter after the compressor (all the way up: off)");
        limit->textFn = [] (double v) { return v >= Comp::kLimitOff - 0.05 ? juce::String ("Off") : "+" + juce::String (v, 1) + " dB"; };
        gain = std::make_unique<Knob> (c.makeupDb, juce::Colour(), 0, 20, 0, "Gain: makeup after the compressor");
        gain->textFn = db;
        for (auto* k : { thresh.get(), limit.get(), gain.get() }) styleKnob (*k);
        stepped (ratio, c.ratio, Comp::kNumRatios, [] (int i) { return juce::String (Comp::kRatios[i], Comp::kRatios[i] < 2 ? 1 : 0) + ":1"; }, "Compress ratio");
        stepped (recovery, c.recovery, Comp::kNumRecoveries, [] (int i)
        {
            const float ms = Comp::kRecoveryMs[i];
            return ms == -1 ? juce::String ("Auto 1 (quick)") : ms == -2 ? juce::String ("Auto 2 (slow)") : juce::String (juce::roundToInt (ms)) + " ms";
        }, "Recovery: how quickly it lets go. The two auto settings recover slowly after long, heavy passages and quickly after short peaks");
        rows = { { { thresh.get(), "THRESHOLD", { "-20", "-5", "+10" }, false }, { &ratio, "RATIO", { "1.5", "2", "3", "4", "6" }, true } },
                 { { &recovery, "RECOVERY", { ".1", ".4", ".8", "1.5", "A1", "A2" }, true }, { limit.get(), "LIMIT", { "+4", "", "OFF" }, false } },
                 { { gain.get(), "GAIN", { "0", "", "+20" }, false } } };

        inB.setClickingTogglesState (true);
        inB.onClick = [this] { comp.in = inB.getToggleState(); };
        key (inB, "IN", "Bus compressor in");
        typeB.onClick = [this] { comp.type = comp.type.load() == 0 ? 1 : 0; updateType(); };
        key (typeB, "TYPE", "Type: '69, the earlier one (slower, softer and warmer), or '78, the later one (quicker, firmer and cleaner)");
        refresh();
    }

    void refresh() override { syncControls(); }

private:
    Comp& comp;
    std::unique_ptr<graphite::Knob> thresh, limit, gain;
    juce::Slider ratio, recovery;
    juce::TextButton inB { "IN" }, typeB;

    void updateType() { typeB.setButtonText (comp.type.load() == 1 ? "'78" : "'69"); }
    void syncControls() override
    {
        follow (*thresh, comp.threshDb.load()); follow (*limit, comp.limitDb.load()); follow (*gain, comp.makeupDb.load());
        follow (ratio, comp.ratio.load()); follow (recovery, comp.recovery.load());
        if (inB.getToggleState() != comp.in.load()) inB.setToggleState (comp.in.load(), juce::dontSendNotification);
        updateType();
    }
};

class FetCompView final : public periodcomp::View
{
public:
    using Comp = mdaw::FetBusComp;
    explicit FetCompView (Comp& c)
        : View (c.grDb, periodcomp::fetPalette(), "F.E.T.  LIMITER", juce::String (juce::CharPointer_UTF8 ("STEREO BUS  \xc2\xb7  UMBERFIELD"))), comp (c)
    {
        using namespace graphite;
        thresh = std::make_unique<Knob> (c.threshDb, juce::Colour(), -20, 10, 0, "Threshold");
        thresh->textFn = db;
        gain = std::make_unique<Knob> (c.makeupDb, juce::Colour(), 0, 20, 0, "Gain: makeup");
        gain->textFn = db;
        mixK = std::make_unique<Knob> (c.mix, juce::Colour(), 0, 1, 1, "Mix: the dry mix blended with the limited one, for parallel compression (100% = all limited)");
        mixK->textFn = [] (double v) { return juce::String (juce::roundToInt (v * 100)) + "%"; };
        for (auto* k : { thresh.get(), gain.get(), mixK.get() }) styleKnob (*k);
        stepped (ratio, c.ratio, Comp::kNumRatios, [] (int i) { return juce::String (Comp::kRatios[i], 0) + ":1"; }, "Ratio (20:1 limits)");
        stepped (attack, c.attack, Comp::kNumAttacks, [] (int i) { return juce::String (Comp::kAttackMs[i], Comp::kAttackMs[i] < 1 ? 2 : 1) + " ms"; }, "Attack");
        stepped (release, c.release, Comp::kNumReleases, [] (int i) { return juce::String (juce::roundToInt (Comp::kReleaseMs[i])) + " ms"; }, "Release");
        rows = { { { thresh.get(), "THRESHOLD", { "-20", "-5", "+10" }, false }, { &ratio, "RATIO", { "2", "4", "8", "20" }, true } },
                 { { &attack, "ATTACK", { ".05", ".2", ".8", "2.5", "8" }, true }, { &release, "RELEASE", { ".05", ".12", ".3", ".7", "1.5" }, true } },
                 { { gain.get(), "GAIN", { "0", "", "+20" }, false }, { mixK.get(), "MIX", { "DRY", "", "WET" }, false } } };
        inB.setClickingTogglesState (true);
        inB.onClick = [this] { comp.in = inB.getToggleState(); };
        key (inB, "IN", "Bus limiter in");
        coupleB.setClickingTogglesState (true);
        coupleB.onClick = [this] { comp.couple = coupleB.getToggleState(); syncControls(); };
        key (coupleB, "COUPLE", "Couple: the two sides share one gain (on), or each side works on its own (off)");
        refresh();
    }

    void refresh() override { syncControls(); }

private:
    Comp& comp;
    std::unique_ptr<graphite::Knob> thresh, gain, mixK;
    juce::Slider ratio, attack, release;
    juce::TextButton inB { "IN" }, coupleB { "ON" };

    void syncControls() override
    {
        follow (*thresh, comp.threshDb.load()); follow (*gain, comp.makeupDb.load()); follow (*mixK, comp.mix.load());
        follow (ratio, comp.ratio.load()); follow (attack, comp.attack.load()); follow (release, comp.release.load());
        if (inB.getToggleState() != comp.in.load()) inB.setToggleState (comp.in.load(), juce::dontSendNotification);
        if (coupleB.getToggleState() != comp.couple.load()) coupleB.setToggleState (comp.couple.load(), juce::dontSendNotification);
        coupleB.setButtonText (comp.couple.load() ? "ON" : "OFF");
    }
};


class ZenerCompView final : public periodcomp::View
{
public:
    using Comp = mdaw::ZenerBusComp;
    explicit ZenerCompView (Comp& c)
        : View (c.grDb, periodcomp::zenerPalette(), "ZENER  LIMITER", juce::String (juce::CharPointer_UTF8 ("STUDIO BUS  \xc2\xb7  UMBERFIELD"))), comp (c)
    {
        using namespace graphite;
        drive = std::make_unique<Knob> (c.driveDb, juce::Colour(), 0, 20, 0, "Drive: how hard the mix goes in. There is no threshold: the harder you drive it, the more it works");
        drive->textFn = db;
        out = std::make_unique<Knob> (c.outputDb, juce::Colour(), -20, 10, 0, "Output: the level coming out (turn it down as you drive it harder)");
        out->textFn = db;
        for (auto* k : { drive.get(), out.get() }) styleKnob (*k);
        stepped (recovery, c.recovery, Comp::kNumRecoveries, [] (int i) { return juce::String (Comp::kRecoveryMs[i] / 1000.0f, 2) + " s"; }, "Recovery");
        rows = { { { drive.get(), "DRIVE", { "0", "", "+20" }, false }, { out.get(), "OUTPUT", { "-20", "", "+10" }, false } },
                 { { &recovery, "RECOVERY", { ".1", ".25", ".5", "1", "2" }, true } } };
        inB.setClickingTogglesState (true);
        inB.onClick = [this] { comp.in = inB.getToggleState(); };
        key (inB, "IN", "Bus limiter in");
        modeB.onClick = [this] { comp.limit = ! comp.limit.load(); syncControls(); };
        key (modeB, "MODE", "Mode: Compress (a gentle 3:1) or Limit (a fast, firm 20:1)");
        refresh();
    }

    void refresh() override { syncControls(); }

private:
    Comp& comp;
    std::unique_ptr<graphite::Knob> drive, out;
    juce::Slider recovery;
    juce::TextButton inB { "IN" }, modeB;

    void syncControls() override
    {
        follow (*drive, comp.driveDb.load()); follow (*out, comp.outputDb.load()); follow (recovery, comp.recovery.load());
        if (inB.getToggleState() != comp.in.load()) inB.setToggleState (comp.in.load(), juce::dontSendNotification);
        modeB.setButtonText (comp.limit.load() ? "LIMIT" : "COMPRESS");
    }
};

// the wide-band desk's stereo bus compressor (NineBusComp.h)
class NineCompView final : public periodcomp::View
{
public:
    using Comp = mdaw::NineBusComp;
    explicit NineCompView (Comp& c)
        : View (c.grDb, periodcomp::ninePalette(), "BUS  COMPRESSOR", juce::String (juce::CharPointer_UTF8 ("WIDE BAND  \xc2\xb7  UMBERFIELD"))), comp (c)
    {
        using namespace graphite;
        thresh = std::make_unique<Knob> (c.threshDb, juce::Colour(), -20, 10, 0, "Threshold");
        thresh->textFn = db;
        makeup = std::make_unique<Knob> (c.makeupDb, juce::Colour(), -5, 15, 0, "Makeup: the level after the compressor");
        makeup->textFn = db;
        mixK = std::make_unique<Knob> (c.mix, juce::Colour(), 0, 1, 1, "Mix: the dry mix blended with the compressed one, for parallel compression (100% = all compressed)");
        mixK->textFn = [] (double v) { return juce::String (juce::roundToInt (v * 100)) + "%"; };
        for (auto* k : { thresh.get(), makeup.get(), mixK.get() }) styleKnob (*k);
        stepped (ratio, c.ratio, 3, [] (int i) { return juce::String (Comp::kRatios[i], 0) + ":1"; }, "Ratio. The knee narrows as it goes up");
        stepped (attack, c.attack, 6, [] (int i) { return juce::String (Comp::kAttackMs[i], Comp::kAttackMs[i] < 1 ? 1 : 0) + " ms"; }, "Attack");
        stepped (release, c.release, 5, [] (int i) { return Comp::kReleaseS[i] < 0 ? juce::String ("Auto") : juce::String (Comp::kReleaseS[i], 1) + " s"; },
                 "Release. Auto lets go quickly after a single peak and slowly after a long loud passage");
        rows = { { { thresh.get(), "THRESHOLD", { "-20", "-5", "+10" }, false }, { &ratio, "RATIO", { "2", "4", "10" }, true } },
                 { { &attack, "ATTACK", { ".1", ".3", "1", "3", "10", "30" }, true }, { &release, "RELEASE", { ".1", ".3", ".6", "1.2", "A" }, true } },
                 { { makeup.get(), "MAKEUP", { "-5", "", "+15" }, false }, { mixK.get(), "MIX", { "DRY", "", "WET" }, false } } };
        inB.setClickingTogglesState (true);
        inB.onClick = [this] { comp.in = inB.getToggleState(); };
        key (inB, "IN", "Bus compressor in");
        cutB.onClick = [this] { comp.lowCut = (comp.lowCut.load() + 1) % 4; syncControls(); };
        key (cutB, "LOW CUT", "Low cut on what it listens to (off, 60, 90, 150 Hz), so the kick and bass don't pull the whole mix down. The mix keeps its lows");
        refresh();
    }

    void refresh() override { syncControls(); }

private:
    Comp& comp;
    std::unique_ptr<graphite::Knob> thresh, makeup, mixK;
    juce::Slider ratio, attack, release;
    juce::TextButton inB { "IN" }, cutB { "OFF" };

    void syncControls() override
    {
        follow (*thresh, comp.threshDb.load()); follow (*makeup, comp.makeupDb.load()); follow (*mixK, comp.mix.load());
        follow (ratio, comp.ratio.load()); follow (attack, comp.attack.load()); follow (release, comp.release.load());
        if (inB.getToggleState() != comp.in.load()) inB.setToggleState (comp.in.load(), juce::dontSendNotification);
        const int cut = juce::jlimit (0, 3, comp.lowCut.load());
        cutB.setButtonText (cut == 0 ? juce::String ("OFF") : juce::String (juce::roundToInt (Comp::kLowCutHz[cut])) + " Hz");
        cutB.setToggleState (cut > 0, juce::dontSendNotification);
    }
};

// the main output's bus compressor: the one the desk in use carries (see the top of this file)
class MasterCompPanel final : public juce::Component, private juce::Timer
{
public:
    explicit MasterCompPanel (Console& c) : console (c), ssl (*c.busComp), diode (*c.diodeComp), fet (*c.fetComp), zener (*c.zenerComp), tube (*c.tubeComp), nine (*c.nineComp), ridge (*c.ridgeComp)
    {
        for (auto* v : all()) addChildComponent (*v);
        ssl.onPopOut = diode.onPopOut = fet.onPopOut = zener.onPopOut = tube.onPopOut = nine.onPopOut = ridge.onPopOut = [this] { if (onPopOut) onPopOut(); };
        choose();
        startTimerHz (5);
    }

    std::function<void()> onPopOut;
    void setPopOutTip (const juce::String& t) { ssl.setPopOutTip (t); diode.setPopOutTip (t); fet.setPopOutTip (t); zener.setPopOutTip (t); tube.setPopOutTip (t); nine.setPopOutTip (t); ridge.setPopOutTip (t); }
    void setPopOutShown (bool b) { ssl.setPopOutShown (b); diode.setPopOutShown (b); fet.setPopOutShown (b); zener.setPopOutShown (b); tube.setPopOutShown (b); nine.setPopOutShown (b); ridge.setPopOutShown (b); }
    void refresh() { ssl.refresh(); diode.refresh(); fet.refresh(); zener.refresh(); tube.refresh(); nine.refresh(); ridge.refresh(); choose(); }
    // the height the one showing looks best at; onSwap says when another one comes up, so the main output lays out anew
    int idealHeight (int width) const
    {
        const auto* c = current();
        return c == &ssl ? BusCompView::idealHeight (width) : c == &ridge ? RidgeCompView::idealHeight (width) : c == &tube ? TubeLimiterView::idealHeight (width) : periodcomp::View::idealHeight (width);
    }
    std::function<void()> onSwap;
    void resized() override { for (auto* v : all()) v->setBounds (getLocalBounds()); }

    // which one shows: the stereo bus compressor while it is in (an old mix keeps it), else the desk's own
    juce::Component* current() const
    {
        if (console.busComp->in.load()) return const_cast<BusCompView*> (&ssl);
        // Ridgeline 16's runs on any desk when in (as it always has), so it shows while it works
        if (console.ridgeComp->in.load() || console.model == mdaw::GraphiteStrip::ridgeline16) return const_cast<RidgeCompView*> (&ridge);
        if (Console::hasDiodeComp (console.model)) return const_cast<DiodeCompView*> (&diode);
        if (Console::hasFetComp (console.model)) return const_cast<FetCompView*> (&fet);
        if (Console::hasZenerComp (console.model)) return const_cast<ZenerCompView*> (&zener);
        if (Console::hasTubeComp (console.model)) return const_cast<TubeLimiterView*> (&tube);
        if (Console::hasNineComp (console.model)) return const_cast<NineCompView*> (&nine);
        return const_cast<BusCompView*> (&ssl);
    }

private:
    Console& console;
    BusCompView ssl;
    DiodeCompView diode;
    FetCompView fet;
    ZenerCompView zener;
    TubeLimiterView tube;
    NineCompView nine;
    RidgeCompView ridge;
    std::array<juce::Component*, 7> all() { return { &ssl, &diode, &fet, &zener, &tube, &nine, &ridge }; }
    void choose()
    {
        auto* want = current();
        bool swapped = false;
        for (auto* v : all()) if (v->isVisible() != (v == want)) { v->setVisible (v == want); swapped = true; }
        if (swapped && onSwap) onSwap();
    }
    void timerCallback() override { choose(); }
};
