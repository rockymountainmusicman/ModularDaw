#pragma once

// Graphite E panels: the channel strip and the mix-bus compressor. Dark grey panel, knob caps coloured by section.
#include <juce_gui_basics/juce_gui_basics.h>
#include "engine/GraphiteE.h"
#include "engine/ConsoleModules.h"
#include "TapeDeck.h"
#include "InsertRack.h"
#include "Edition.h"
#include "KnobArt.h"

namespace graphite
{
    // cap colours by section
    const juce::Colour panel { 0xff2a2d31 }, panelEdge { 0xff151618 }, text { 0xffc9ced4 }, dim { 0xffa9b0b8 };
    const juce::Colour red { 0xffc8453a }, green { 0xff3f9f5a }, blue { 0xff3d6fb8 }, brown { 0xff7a5537 },
                       white { 0xffd9d7cf }, grey { 0xff9aa0a7 }, yellow { 0xffd8b23f }, black { 0xff1a1b1d };

    struct Look final : juce::LookAndFeel_V4
    {
        Look()
        {
            setColour (juce::TooltipWindow::backgroundColourId, juce::Colour (0xff111214));
            setColour (juce::BubbleComponent::backgroundColourId, juce::Colour (0xff111214));
            setColour (juce::BubbleComponent::outlineColourId, juce::Colour (0xff3a3e44));
            setColour (juce::TextButton::buttonColourId, juce::Colour (0xff3a3e44));
        }

        void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float a0, float a1, juce::Slider& s) override
        {
            const auto cap = s.findColour (juce::Slider::rotarySliderFillColourId);
            const float d = (float) std::min (w, h) - 2.0f, cx = (float) x + (float) w * 0.5f, cy = (float) y + (float) h * 0.5f, rad = d * 0.5f;
            const int style = (int) s.getProperties().getWithDefault ("knob", 0);
            const float a = a0 + pos * (a1 - a0);
            if (knobart::isSolid (style))   // the console's own knobs: lit solid objects, one design for each desk
            {
                knobart::draw (g, juce::Rectangle<float> (d + 2.0f, d + 2.0f).withCentre ({ cx, cy }), style, cap, a);
                return;
            }
            if (style == 3)   // the bus compressor's knobs: a black knurled skirt and a big turquoise cap with a white line
            {
                g.setColour (juce::Colour (0x66000000)); g.fillEllipse (cx - rad + 1.5f, cy - rad + 2.5f, d, d);   // shadow
                g.setGradientFill (juce::ColourGradient (juce::Colour (0xff3a3c40), cx, cy - rad, juce::Colour (0xff0c0c0e), cx, cy + rad, false));
                g.fillEllipse (cx - rad, cy - rad, d, d);
                g.setColour (juce::Colour (0x30ffffff));
                for (int k = 0; k < 36; ++k)   // knurling
                {
                    const float ta = (float) k / 36.0f * juce::MathConstants<float>::twoPi;
                    g.drawLine (cx + std::sin (ta) * rad * 0.84f, cy - std::cos (ta) * rad * 0.84f, cx + std::sin (ta) * rad * 0.98f, cy - std::cos (ta) * rad * 0.98f, 0.7f);
                }
                const float cr = rad * 0.74f;
                const juce::Colour turq (0xff3fb8d9);
                g.setGradientFill (juce::ColourGradient (turq.brighter (0.45f), cx - cr * 0.4f, cy - cr * 0.7f, turq.darker (0.35f), cx + cr * 0.3f, cy + cr, true));
                g.fillEllipse (cx - cr, cy - cr, cr * 2, cr * 2);
                g.setColour (juce::Colour (0x55ffffff)); g.drawEllipse (cx - cr + 0.5f, cy - cr + 0.5f, cr * 2 - 1, cr * 2 - 1, 0.8f);
                g.setColour (juce::Colour (0x40ffffff)); g.fillEllipse (cx - cr * 0.55f, cy - cr * 0.75f, cr * 0.9f, cr * 0.5f);   // shine
                juce::Path p; p.addRoundedRectangle (-1.2f, -cr * 0.98f, 2.4f, cr * 0.62f, 1.0f);
                g.setColour (juce::Colours::white);
                g.fillPath (p, juce::AffineTransform::rotation (a).translated (cx, cy));
                return;
            }
            // skirt
            g.setColour (juce::Colour (0xff0e0f10)); g.fillEllipse (cx - rad, cy - rad, d, d);
            // cap
            const float cr = rad * 0.78f;
            g.setGradientFill (juce::ColourGradient (cap.brighter (0.25f), cx, cy - cr, cap.darker (0.45f), cx, cy + cr, false));
            g.fillEllipse (cx - cr, cy - cr, cr * 2, cr * 2);
            // pointer
            juce::Path p; p.addRoundedRectangle (-1.1f, -rad, 2.2f, rad * 0.62f, 1.0f);
            g.setColour (juce::Colours::white.withAlpha (0.92f));
            g.fillPath (p, juce::AffineTransform::rotation (a).translated (cx, cy));
        }

        // ---- faders: a deep slot, a dB scale beside it and a white ridged cap ----
        static float capWidth (const juce::Slider& s) { return juce::jlimit (16.0f, 34.0f, (float) s.getWidth() * 0.4f); }
        static float capHeight (const juce::Slider& s) { return juce::jlimit (24.0f, 46.0f, capWidth (s) * 1.35f); }
        int getSliderThumbRadius (juce::Slider& s) override
        {
            if (s.getSliderStyle() == juce::Slider::LinearVertical) return juce::roundToInt (capHeight (s) * 0.5f);
            return juce::LookAndFeel_V4::getSliderThumbRadius (s);
        }
        void drawLinearSlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float minPos, float maxPos,
                               juce::Slider::SliderStyle style, juce::Slider& s) override
        {
            if (style != juce::Slider::LinearVertical)
            {
                juce::LookAndFeel_V4::drawLinearSlider (g, x, y, w, h, pos, minPos, maxPos, style, s);
                return;
            }
            const float cw = capWidth (s), ch = capHeight (s);
            const bool room = (float) w >= cw + 30.0f;          // a scale fits beside the slot
            const float slotX = room ? (float) x + std::max (cw * 0.5f + 2.0f, (float) w * 0.36f) : (float) x + (float) w * 0.5f;
            const float top = (float) y, bottom = (float) (y + h);
            // the slot: a dark groove with a lit lower lip
            juce::Rectangle<float> slot (slotX - 3.0f, top - 4.0f, 6.0f, bottom - top + 8.0f);
            g.setColour (juce::Colour (0xff050506)); g.fillRoundedRectangle (slot, 3.0f);
            g.setColour (juce::Colour (0xff2c2f34)); g.drawRoundedRectangle (slot.expanded (1.0f), 3.5f, 1.0f);
            g.setColour (juce::Colour (0x22ffffff)); g.drawLine (slot.getRight() + 1.2f, slot.getY() + 2, slot.getRight() + 1.2f, slot.getBottom() - 2, 0.8f);
            // the scale
            if (room && s.getMaximum() > s.getMinimum())
            {
                const double marks[] = { 10, 5, 0, -5, -10, -20, -30, -40, -60 };
                g.setFont (juce::FontOptions (juce::jlimit (8.0f, 10.5f, (float) w * 0.16f), juce::Font::bold));
                float last = -100.0f;
                for (double m : marks)
                {
                    if (m > s.getMaximum() || m < s.getMinimum()) continue;
                    const float yy = top + (float) (1.0 - s.valueToProportionOfLength (m)) * (bottom - top);
                    if (yy - last < 11.0f && m != 0) continue;   // too close to the one above: leave it out
                    last = yy;
                    const bool unity = m == 0;
                    g.setColour (unity ? juce::Colour (0xffe6e2d8) : juce::Colour (0xffa9b0b8));
                    g.drawLine (slotX + 6, yy, slotX + (unity ? 14.0f : 10.0f), yy, unity ? 1.4f : 1.0f);
                    g.drawLine (slotX - (unity ? 14.0f : 10.0f), yy, slotX - 6, yy, unity ? 1.4f : 1.0f);
                    const auto t = m > 0 ? "+" + juce::String ((int) m) : juce::String ((int) m);
                    const float lx = slotX + cw * 0.5f + 4.0f;
                    g.drawText (unity ? juce::String ("0") : t, juce::Rectangle<float> (lx, yy - 6, (float) (x + w) - lx, 12),
                                juce::Justification::centredLeft, false);
                }
            }
            // the cap: white, ridged, with a black line at its middle (where to read the level)
            auto cap = juce::Rectangle<float> (cw, ch).withCentre ({ slotX, pos });
            g.setColour (juce::Colour (0x70000000)); g.fillRoundedRectangle (cap.translated (1.5f, 3.0f), 3.0f);
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xfff7f6f2), cap.getX(), cap.getY(), juce::Colour (0xffb9b8b2), cap.getX(), cap.getBottom(), false));
            g.fillRoundedRectangle (cap, 3.0f);
            const int ridges = juce::jlimit (3, 7, (int) (ch / 7.0f));
            for (int k = 0; k < ridges; ++k)
            {
                const float t = (float) (k + 1) / (float) (ridges + 1);
                const float yy = cap.getY() + t * cap.getHeight();
                if (std::abs (yy - cap.getCentreY()) < 2.5f) continue;
                g.setColour (juce::Colour (0x40000000)); g.drawLine (cap.getX() + 2, yy, cap.getRight() - 2, yy, 1.0f);
                g.setColour (juce::Colour (0x90ffffff)); g.drawLine (cap.getX() + 2, yy + 1, cap.getRight() - 2, yy + 1, 0.8f);
            }
            g.setColour (juce::Colour (0xff141416)); g.fillRect (cap.getX() + 1.5f, cap.getCentreY() - 1.0f, cap.getWidth() - 3.0f, 2.0f);
            g.setColour (juce::Colour (0xff6d6c68)); g.drawRoundedRectangle (cap, 3.0f, 0.8f);
        }

        // console keys (buttons with the "key" property): a light grey cap in a black bezel, lit in its colour when on
        void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& bg, bool over, bool down) override
        {
            if (! (bool) b.getProperties().getWithDefault ("key", false))
            {
                juce::LookAndFeel_V4::drawButtonBackground (g, b, bg, over, down);
                return;
            }
            auto r = b.getLocalBounds().toFloat();
            g.setColour (juce::Colour (0xff070708)); g.fillRoundedRectangle (r, 2.5f);           // the bezel
            auto cap = r.reduced (2.0f).withTrimmedBottom (down ? 0.0f : 1.0f).translated (0, down ? 1.0f : 0.0f);
            const bool on = b.getToggleState();
            const auto lit = b.findColour (juce::TextButton::buttonOnColourId);
            const auto c0 = on ? lit.brighter (0.35f) : juce::Colour (0xffe6e6e2), c1 = on ? lit.darker (0.25f) : juce::Colour (0xffa9a9a4);
            g.setGradientFill (juce::ColourGradient (c0, cap.getX(), cap.getY(), c1, cap.getX(), cap.getBottom(), false));
            g.fillRoundedRectangle (cap, 2.0f);
            if (on) { g.setColour (lit.withAlpha (0.35f)); g.drawRoundedRectangle (r.reduced (0.5f), 2.5f, 1.0f); }   // glow at the bezel
            g.setColour (juce::Colour (0x80ffffff)); g.drawLine (cap.getX() + 2, cap.getY() + 0.8f, cap.getRight() - 2, cap.getY() + 0.8f, 0.8f);
            g.setColour (juce::Colour (0x50000000)); g.drawLine (cap.getX() + 1, cap.getBottom() - 0.5f, cap.getRight() - 1, cap.getBottom() - 0.5f, 1.0f);
            if (over && ! on) { g.setColour (juce::Colour (0x18ffffff)); g.fillRoundedRectangle (cap, 2.0f); }
        }

        // text uses the whole button (the default leaves wide margins, too wide for the strip's small switches)
        void drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool) override
        {
            g.setFont (getTextButtonFont (b, b.getHeight()));
            g.setColour (b.findColour (b.getToggleState() ? juce::TextButton::textColourOnId : juce::TextButton::textColourOffId)
                          .withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.5f));
            g.drawFittedText (b.getButtonText(), b.getLocalBounds().reduced (1, 0), juce::Justification::centred, 1, 1.0f);
        }

        juce::Font getTextButtonFont (juce::TextButton& b, int h) override
        {
            // shrink the text until it fits the button, so small switches never show "..."
            float size = std::min (11.0f, (float) h * 0.62f);
            juce::Font f (juce::FontOptions (size, juce::Font::bold));
            while (size > 6.5f && juce::GlyphArrangement::getStringWidth (f, b.getButtonText()) > (float) b.getWidth() - 3.0f)
                f = juce::Font (juce::FontOptions (size -= 0.5f, juce::Font::bold));
            return f;
        }
    };

    inline Look& look() { static Look l; return l; }

    // a control that leaves the right button alone: a right-click on a strip opens the track's menu wherever it lands
    // (Umberto, December 26), so it must not also press a key or move a knob
    template <class Base> struct LeftOnly : Base
    {
        using Base::Base;
        void mouseDown (const juce::MouseEvent& e) override { if (! e.mods.isPopupMenu()) Base::mouseDown (e); }
        void mouseDrag (const juce::MouseEvent& e) override { if (! e.mods.isPopupMenu()) Base::mouseDrag (e); }
        void mouseUp (const juce::MouseEvent& e) override { if (! e.mods.isPopupMenu()) Base::mouseUp (e); }
    };

    // a small knob bound to an atomic<float>
    struct Knob final : juce::Slider
    {
        Knob (std::atomic<float>& v, juce::Colour cap, double lo, double hi, double def, const juce::String& tip,
              const juce::String& suffix = {}, double mid = 0.0)
            : value (v)
        {
            setSliderStyle (RotaryHorizontalVerticalDrag);
            setTextBoxStyle (NoTextBox, false, 0, 0);
            setColour (rotarySliderFillColourId, cap);
            setRange (lo, hi, 0.0);
            if (mid > lo && mid < hi) setSkewFactorFromMidPoint (mid);
            setValue (v.load(), juce::dontSendNotification);
            setDoubleClickReturnValue (true, def);
            setTooltip (tip);
            setTextValueSuffix (suffix);
            setPopupDisplayEnabled (true, true, nullptr);
            setNumDecimalPlacesToDisplay (hi - lo > 100 ? 0 : 1);
            onValueChange = [this] { value = (float) getValue(); };
            setMouseDragSensitivity (180);
        }
        juce::String getTextFromValue (double v) override
        {
            if (textFn) return textFn (v);
            return juce::Slider::getTextFromValue (v);
        }
        // a round knob answers only on the knob itself, so a small one can sit in the corner between two large ones
        bool hitTest (int x, int y) override
        {
            if (! round) return juce::Slider::hitTest (x, y);
            const float r = (float) getWidth() * 0.5f;
            return juce::Point<float> ((float) x + 0.5f, (float) y + 0.5f).getDistanceFrom ({ r, r }) <= r;
        }
        void mouseDown (const juce::MouseEvent& e) override { if (! e.mods.isPopupMenu()) juce::Slider::mouseDown (e); }
        void mouseDrag (const juce::MouseEvent& e) override { if (! e.mods.isPopupMenu()) juce::Slider::mouseDrag (e); }
        void mouseUp (const juce::MouseEvent& e) override { if (! e.mods.isPopupMenu()) juce::Slider::mouseUp (e); }
        bool round = false;
        std::function<juce::String (double)> textFn;
        std::atomic<float>& value;
    };


    // the outer ring of a double knob (the Marlow 73's bands): the frequencies printed round it, the one in use lit.
    // Click a printed frequency to jump to it, roll the wheel for one step, or drag round the ring. It answers only
    // on the ring, so the gain knob in its middle takes its own clicks.
    struct StepRing final : juce::Component, public juce::SettableTooltipClient
    {
        StepRing (Knob& f, std::vector<float> st, juce::Colour inkColour) : freq (f), steps (std::move (st)), ink (inkColour)
        {
            setRepaintsOnMouseActivity (true);
        }
        int current() const
        {
            int best = 0;
            for (int i = 1; i < (int) steps.size(); ++i)
                if (std::abs (std::log (steps[(size_t) i] / (float) freq.getValue())) < std::abs (std::log (steps[(size_t) best] / (float) freq.getValue()))) best = i;
            return best;
        }
        void choose (int i)
        {
            i = std::clamp (i, 0, (int) steps.size() - 1);
            if (i != current()) freq.setValue (steps[(size_t) i], juce::sendNotificationSync);
            repaint();
        }
        float angleOf (int i) const
        {
            const int n = (int) steps.size();
            return juce::MathConstants<float>::pi * (-0.75f + 1.5f * (n > 1 ? (float) i / (float) (n - 1) : 0.5f));
        }
        juce::Point<float> centre() const { return getLocalBounds().toFloat().getCentre(); }
        float outer() const { return (float) std::min (getWidth(), getHeight()) * 0.5f; }
        bool hitTest (int x, int y) override
        {
            const float d = juce::Point<float> ((float) x + 0.5f, (float) y + 0.5f).getDistanceFrom (centre());
            return d <= outer() && d >= inner;
        }
        int nearest (juce::Point<float> p) const
        {
            const auto c = centre();
            const float a = std::atan2 (p.x - c.x, c.y - p.y);   // 0 at the top, clockwise
            int best = 0;
            for (int i = 1; i < (int) steps.size(); ++i)
                if (std::abs (angleOf (i) - a) < std::abs (angleOf (best) - a)) best = i;
            return best;
        }
        void mouseDown (const juce::MouseEvent& e) override { if (! e.mods.isPopupMenu()) choose (nearest (e.position)); }
        void mouseDrag (const juce::MouseEvent& e) override { if (! e.mods.isPopupMenu()) choose (nearest (e.position)); }
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w) override
        {
            const float d = std::abs (w.deltaY) > std::abs (w.deltaX) ? w.deltaY : -w.deltaX;
            if (d == 0) return;
            choose (current() + ((d > 0) != w.isReversed ? 1 : -1));
        }
        void paint (juce::Graphics& g) override
        {
            const auto c = centre();
            const float ro = outer() - 0.5f, rk = inner - 1.0f;
            g.setColour (juce::Colours::black.withAlpha (0.28f));
            g.fillEllipse (c.x - ro, c.y - ro, ro * 2, ro * 2);
            g.setColour (ink.withAlpha (0.35f));
            g.drawEllipse (c.x - ro, c.y - ro, ro * 2, ro * 2, 1.0f);
            const int on = current();
            shown = on;
            const float rt = (ro + rk) * 0.5f + 2.0f;   // clear of the gain knob's scale
            g.setFont (juce::FontOptions (std::max (8.0f, ro * 0.27f), juce::Font::bold));
            for (int i = 0; i < (int) steps.size(); ++i)
            {
                const float a = angleOf (i);
                const juce::Point<float> p (c.x + rt * std::sin (a), c.y - rt * std::cos (a));
                const auto box = juce::Rectangle<float> (24.0f, 11.0f).withCentre (p);
                if (i == on)
                {
                    g.setColour (juce::Colour (0xffe9b44c));
                    g.fillRoundedRectangle (box.reduced (1.0f, 0.0f), 3.0f);
                    g.setColour (juce::Colours::black);
                }
                else g.setColour (ink.withAlpha (isMouseOver() ? 0.95f : 0.75f));
                g.drawText (label (steps[(size_t) i]), box, juce::Justification::centred, false);
            }
        }
        static juce::String label (float hz)
        {
            if (hz < 1000.0f) return juce::String (juce::roundToInt (hz));
            return juce::String (hz / 1000.0f, hz < 10000.0f && std::fmod (hz, 1000.0f) != 0.0f ? 1 : 0);
        }
        Knob& freq;
        std::vector<float> steps;
        juce::Colour ink;
        float inner = 10.0f;   // the gain knob's radius: the ring answers outside it
        int shown = -1;        // the step last drawn lit
    };

    // a latching switch bound to an atomic<bool>
    struct Switch final : juce::TextButton
    {
        Switch (const juce::String& label, std::atomic<bool>& v, juce::Colour on, const juce::String& tip) : juce::TextButton (label), value (v)
        {
            setClickingTogglesState (true);
            setToggleState (v.load(), juce::dontSendNotification);
            setColour (buttonOnColourId, on);
            setColour (textColourOnId, juce::Colours::black);
            setTooltip (tip);
            onClick = [this] { value = getToggleState(); if (onChange) onChange(); };
        }
        void mouseDown (const juce::MouseEvent& e) override { if (! e.mods.isPopupMenu()) juce::TextButton::mouseDown (e); }
        void mouseDrag (const juce::MouseEvent& e) override { if (! e.mods.isPopupMenu()) juce::TextButton::mouseDrag (e); }
        void mouseUp (const juce::MouseEvent& e) override { if (! e.mods.isPopupMenu()) juce::TextButton::mouseUp (e); }
        std::atomic<bool>& value;
        std::function<void()> onChange;
    };

    // each console's look: panel, ink, knob caps by section, the knob style, and how worn it is
    struct Theme
    {
        juce::String name;
        juce::Colour panelTop, panelBottom, edge, ink, header, inputCap, filterCap, dynCap, gateCap, hfCap, hmfCap, lmfCap, lfCap, auxCap, panCap;
        int knobStyle = knobart::eSeries;   // each desk has a knob of its own (KnobArt.h)
        float wear = 0.25f;     // scratches and rubbing, 0 .. 1
    };
    inline const Theme& theme (int model)
    {
        static const std::array<Theme, 8> t { {
            { "Graphite E", juce::Colour (0xff2e3135), juce::Colour (0xff26292c), juce::Colour (0xff151618), juce::Colour (0xffa9b0b8), juce::Colour (0xff1f2124),
              red, white, grey, green, red, green, blue, brown, yellow, blue, knobart::eSeries, 0.25f },
            { "Albion A", juce::Colour (0xff8a7356), juce::Colour (0xff6e5a42), juce::Colour (0xff3a2d20), juce::Colour (0xfff1e6cf), juce::Colour (0xff4a3a2a),
              juce::Colour (0xffb8432f), juce::Colour (0xffd9d2c0), grey, green, juce::Colour (0xffb8432f), juce::Colour (0xff2f6aa8), juce::Colour (0xff2f6aa8),
              juce::Colour (0xff2a2a2a), juce::Colour (0xffe0b040), juce::Colour (0xffd9d2c0), knobart::albion, 0.75f },
            { "Northgate 12", juce::Colour (0xff7b8288), juce::Colour (0xff626970), juce::Colour (0xff2b2f33), juce::Colour (0xfff2f0e8), juce::Colour (0xff3d4348),
              juce::Colour (0xfff2f0e8), juce::Colour (0xfff2f0e8), juce::Colour (0xffe8c050), green, juce::Colour (0xfff2f0e8), juce::Colour (0xffe8c050),
              juce::Colour (0xfff2f0e8), juce::Colour (0xfff2f0e8), juce::Colour (0xffe8c050), juce::Colour (0xfff2f0e8), knobart::northgate, 0.8f },
            { "Marlow 73", juce::Colour (0xff4f6275), juce::Colour (0xff3e4f60), juce::Colour (0xff1c242c), juce::Colour (0xffe9edf0), juce::Colour (0xff2c3946),
              juce::Colour (0xffb02a2a), juce::Colour (0xff7a7f86), grey, green, juce::Colour (0xff3a3d42), juce::Colour (0xff3a3d42), juce::Colour (0xff3a63a8),
              juce::Colour (0xffb02a2a), juce::Colour (0xff3a3d42), juce::Colour (0xff7a7f86), knobart::marlow, 0.6f },
            // Ridgeline 16: slate-grey panel, white ink, coloured caps by band (orange gain, blue HF, grey-green mid, black LF)
            { "Ridgeline 16", juce::Colour (0xff5b6168), juce::Colour (0xff474c52), juce::Colour (0xff22262a), juce::Colour (0xfff4f4ef), juce::Colour (0xff2e3236),
              juce::Colour (0xffd8752f), juce::Colour (0xffc9ccd0), grey, green, juce::Colour (0xff3d78c2), juce::Colour (0xff6f8a6a), juce::Colour (0xff6f8a6a),
              juce::Colour (0xff1e1f21), juce::Colour (0xffe6c14a), juce::Colour (0xffc9ccd0), knobart::ridgeline, 0.35f },
            // Hartwell 80: a darker blue-grey panel than the Marlow's, red HF, blue mids, grey LF, as on big 70s British desks
            { "Hartwell 80", juce::Colour (0xff3f4d5c), juce::Colour (0xff334050), juce::Colour (0xff161c22), juce::Colour (0xffe6eaee), juce::Colour (0xff25303b),
              juce::Colour (0xffb02a2a), juce::Colour (0xff7a7f86), grey, green, juce::Colour (0xffb02a2a), juce::Colour (0xff3a63a8), juce::Colour (0xff3a63a8),
              juce::Colour (0xff55595f), juce::Colour (0xff3a3d42), juce::Colour (0xff7a7f86), knobart::marlow, 0.55f },
            // Cumberland 57: warm umber-grey enamel, cream lettering and brass lines, the knobs coloured by what they do
            { "Cumberland 57", juce::Colour (0xff756a5c), juce::Colour (0xff554c41), juce::Colour (0xff1d1813), juce::Colour (0xfff6ebcf), juce::Colour (0xff2b241d),
              juce::Colour (0xffa5281d), juce::Colour (0xff1c1917), grey, green, juce::Colour (0xff2c4f7c), juce::Colour (0xff1c1917), juce::Colour (0xff1c1917),
              juce::Colour (0xff2f6b46), juce::Colour (0xff1c1917), juce::Colour (0xffd9cba4), knobart::cumberland, 0.35f },
            // Evenlode 95: bottle-green enamel and nickel lines, ivory lettering, a colour for each section
            { "Evenlode 95", juce::Colour (0xff2f5a50), juce::Colour (0xff1f4039), juce::Colour (0xff0b1512), juce::Colour (0xfff3ecd6), juce::Colour (0xff11261f),
              juce::Colour (0xffb5342a), juce::Colour (0xffe6dcc0), juce::Colour (0xffd9a441), juce::Colour (0xff5fae7a), juce::Colour (0xffc2503a), juce::Colour (0xff3f86a8),
              juce::Colour (0xff6d5aa0), juce::Colour (0xff8a5a34), juce::Colour (0xff1e2321), juce::Colour (0xffe6dcc0), knobart::evenlode, 0.15f },
        } };
        return t[(size_t) juce::jlimit (0, (int) t.size() - 1, model)];
    }

    // scratches, rubbing and grime, the same every time for a given strip; drawn once per size
    inline void paintWear (juce::Graphics& g, juce::Rectangle<float> b, float amount, juce::int64 seed)
    {
        juce::Random rnd (seed);
        const int scratches = (int) (amount * b.getHeight() / 9.0f);
        for (int i = 0; i < scratches; ++i)
        {
            const float x = b.getX() + rnd.nextFloat() * b.getWidth(), y = b.getY() + rnd.nextFloat() * b.getHeight();
            const float len = 4.0f + rnd.nextFloat() * 22.0f, ang = (rnd.nextFloat() - 0.5f) * 1.2f + (rnd.nextBool() ? 0.0f : 1.57f);
            g.setColour ((rnd.nextBool() ? juce::Colours::white : juce::Colours::black).withAlpha (0.05f + rnd.nextFloat() * 0.12f * amount));
            g.drawLine (x, y, x + std::cos (ang) * len, y + std::sin (ang) * len, 0.5f + rnd.nextFloat() * 0.6f);
        }
        // hand wear: lighter patches where fingers rest, and darker grime at the edges
        for (int i = 0; i < (int) (amount * 6); ++i)
        {
            const float cy = b.getY() + rnd.nextFloat() * b.getHeight(), r = 10.0f + rnd.nextFloat() * 18.0f;
            g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.05f * amount), b.getCentreX(), cy,
                                                     juce::Colours::transparentWhite, b.getCentreX() + r, cy, true));
            g.fillEllipse (b.getCentreX() - r, cy - r, r * 2, r * 2);
        }
        g.setGradientFill (juce::ColourGradient (juce::Colours::black.withAlpha (0.25f * amount), b.getX(), b.getY(),
                                                 juce::Colours::transparentBlack, b.getX() + 8, b.getY(), false));
        g.fillRect (b.withWidth (8));
        g.setGradientFill (juce::ColourGradient (juce::Colours::black.withAlpha (0.25f * amount), b.getRight(), b.getY(),
                                                 juce::Colours::transparentBlack, b.getRight() - 8, b.getY(), false));
        g.fillRect (b.withLeft (b.getRight() - 8));
    }

    inline juce::String hz (double v) { return v >= 1000 ? juce::String (v / 1000.0, v >= 10000 ? 1 : 2) + " kHz" : juce::String ((int) std::round (v)) + " Hz"; }
    inline juce::String db (double v) { return (v > 0 ? "+" : "") + juce::String (v, 1) + " dB"; }
}

// The strip of masking tape across the bottom of a channel, written on in marker: the track's name, as engineers used
// to label a desk. Double-click to write on it (Enter keeps it, Esc leaves it), right-click to peel it off. It is the
// same name the reel shows, so naming a track in either place names it in both, and it is one Ctrl Z.
class ScribbleTape final : public juce::Component, public juce::SettableTooltipClient
{
public:
    std::function<juce::String()> text;                    // the name now (empty = blank tape)
    std::function<void (const juce::String&)> onWrite;     // empty string = peel it off

    ScribbleTape() { setTooltip ("Double-click to write the track's name on the tape; right-click to peel it off"); }

    void refresh()
    {
        const auto t = text ? text() : juce::String();
        if (t != shown) { shown = t; repaint(); }
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (1.0f, 2.0f);
        const auto seed = (juce::int64) reinterpret_cast<std::uintptr_t> (this);
        juce::Random rnd (seed);
        // a torn strip: ragged short ends, slightly askew, a soft shadow, the cream paper a bit uneven
        juce::Path p;
        const int teeth = 5;
        p.startNewSubPath (r.getX() + rnd.nextFloat() * 2, r.getY());
        p.lineTo (r.getRight() - rnd.nextFloat() * 2, r.getY() + 0.5f);
        for (int i = 1; i <= teeth; ++i)
            p.lineTo (r.getRight() - (i % 2 ? 1.5f + rnd.nextFloat() * 1.5f : rnd.nextFloat()), r.getY() + r.getHeight() * (float) i / (float) teeth);
        p.lineTo (r.getX() + rnd.nextFloat() * 2, r.getBottom() - 0.5f);
        for (int i = teeth - 1; i >= 1; --i)
            p.lineTo (r.getX() + (i % 2 ? 1.5f + rnd.nextFloat() * 1.5f : rnd.nextFloat()), r.getY() + r.getHeight() * (float) i / (float) teeth);
        p.closeSubPath();
        const float tilt = (rnd.nextFloat() - 0.5f) * 0.03f;
        p.applyTransform (juce::AffineTransform::rotation (tilt, r.getCentreX(), r.getCentreY()));

        g.setColour (juce::Colours::black.withAlpha (0.35f));
        g.fillPath (p, juce::AffineTransform::translation (0.8f, 1.2f));
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xffeee4c6), r.getX(), r.getY(), juce::Colour (0xffdccfa8), r.getX(), r.getBottom(), false));
        g.fillPath (p);
        g.setColour (juce::Colour (0x18000000));          // crinkles
        for (int i = 0; i < 3; ++i)
        {
            const float x = r.getX() + 6 + rnd.nextFloat() * (r.getWidth() - 12);
            g.drawLine (x, r.getY() + 1, x + (rnd.nextFloat() - 0.5f) * 4, r.getBottom() - 1, 0.6f);
        }

        if (shown.isNotEmpty())
        {
            g.saveState();
            g.addTransform (juce::AffineTransform::rotation (tilt, r.getCentreX(), r.getCentreY()));
            g.setColour (juce::Colour (0xff1b2147));          // marker ink
            auto f = juce::Font (juce::FontOptions (juce::Font::getDefaultSansSerifFontName(), 14.0f, juce::Font::bold | juce::Font::italic));
            f.setHorizontalScale (0.92f);
            g.setFont (f);
            g.drawFittedText (shown, r.reduced (4, 0).toNearestInt(), juce::Justification::centred, 1, 0.6f);
            g.restoreState();
        }
    }

    void mouseDoubleClick (const juce::MouseEvent&) override { edit(); }
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu()) return;
        juce::PopupMenu m;
        m.addItem ("Write on the tape (double-click)", [this] { edit(); });
        m.addItem ("Peel it off", shown.isNotEmpty(), false, [this] { if (onWrite) onWrite ({}); refresh(); });
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this));
    }

    void edit()
    {
        box = std::make_unique<juce::TextEditor>();
        auto& b = *box;
        b.setText (shown, false);
        b.selectAll();
        b.setJustification (juce::Justification::centred);
        b.setFont (juce::FontOptions (13.0f, juce::Font::bold));
        b.setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xffeee4c6));
        b.setColour (juce::TextEditor::textColourId, juce::Colour (0xff1b2147));
        b.setColour (juce::TextEditor::highlightedTextColourId, juce::Colour (0xff1b2147));
        b.setIndents (2, 1);
        b.setBounds (getLocalBounds());
        auto finish = [this] (bool keep)
        {
            if (box == nullptr || ! box->isVisible()) return;
            const auto t = box->getText().trim();
            box->setVisible (false);
            juce::MessageManager::callAsync ([sp = juce::Component::SafePointer<ScribbleTape> (this)] { if (sp != nullptr) sp->box.reset(); });
            if (keep && t != shown && onWrite) onWrite (t);
            refresh();
        };
        b.onReturnKey = [finish] { finish (true); };
        b.onFocusLost = [finish] { finish (true); };
        b.onEscapeKey = [finish] { finish (false); };
        addAndMakeVisible (b);
        b.grabKeyboardFocus();
    }

private:
    juce::String shown;
    std::unique_ptr<juce::TextEditor> box;
};

// One Graphite E channel strip: input, filters, dynamics, EQ, inserts, tape arm, mute, pan, fader.
class StripView final : public juce::Component
{
public:
    static constexpr int kWidth = 80, kIdealHeight = 860, kMinFader = 120;
    // the shortest a channel strip (with sends) can be before its fader gets squeezed; the console scrolls below this
    static constexpr int kTape = 22;   // the masking-tape name strip at the bottom
    static constexpr int kMinHeight = 860;
    std::function<void (InsertRack&, int slot, juce::Component& anchor)> onInsert;
    // an instrument track records MIDI onto the reel: its R arms that
    void setArm (std::atomic<bool>& flag, const juce::String& tip)
    {
        armFlag = &flag;
        arm.setToggleState (flag.load(), juce::dontSendNotification);
        arm.setTooltip (tip);
        addAndMakeVisible (arm);
        resized();
    }

    std::function<void (juce::Component& anchor)> onTrackMenu;   // right-click (or click) on the track name: copy / paste settings
    std::function<juce::String (int bus)> busName;               // the name of aux bus k, empty if there is none yet
    std::function<void()> onAddBus;                              // make the next aux bus (from the SENDS panel)
    std::function<juce::uint32()> getRoute;                      // the assign keys (Console::Channel::route), if the track has them
    std::function<void (juce::uint32)> setRoute;

    // the masking tape at the bottom: what it says, and what writing on it does (tracks and instruments only)
    void setScribble (std::function<juce::String()> text, std::function<void (const juce::String&)> write)
    {
        scribble.text = std::move (text); scribble.onWrite = std::move (write);
        hasTape = true;
        addAndMakeVisible (scribble);
        scribble.refresh();
        resized();
    }

    // the track's input, by the number at the top: what it shows, and its click (a menu of every input)
    void setInput (std::function<juce::String()> text, std::function<void (juce::Component&)> click)
    {
        inputText = std::move (text);
        inputB.onClick = [this, click = std::move (click)] { click (inputB); };
        inputB.setTooltip ("This track's input: click for any input of the interface, or two summed into this track");
        inputB.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff2a2d31));
        inputB.setColour (juce::TextButton::textColourOffId, juce::Colour (0xffe9d9a8));
        refreshInput();
        addAndMakeVisible (inputB);
        resized();
    }
    void refreshInput() { if (inputText) { const auto t = inputText(); if (t != inputB.getButtonText()) inputB.setButtonText (t); } }

    void setTitleTooltip (const juce::String& t) { title.setTooltip (t); }
    void setTitleColour (juce::Colour c) { title.setColour (juce::Label::textColourId, c); }
    // the track's colour from the Reel (0 = none): a band across the top of the strip, behind its number
    std::function<juce::uint32()> trackColour;

    // the number plate: a click opens the track menu; dragging it moves the strip along the console (onMove: the
    // strip's left edge, in its parent; then where it was let go, or -1 while it is still being dragged)
    std::function<void (int x, bool done)> onMove;
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.eventComponent == &title) { titleDragging = false; if (! onMove || e.mods.isPopupMenu()) { if (onTrackMenu) onTrackMenu (title); titleClicked = true; } else titleClicked = false; }
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (e.eventComponent != &title || titleClicked || ! onMove || getParentComponent() == nullptr) return;
        if (! titleDragging && e.getDistanceFromDragStart() < 6) return;
        if (! titleDragging) { titleDragging = true; grabStart = getX(); toFront (false); setAlpha (0.85f); }
        onMove (grabStart + e.getDistanceFromDragStartX(), false);
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (e.eventComponent != &title || titleClicked) return;
        if (titleDragging) { titleDragging = false; setAlpha (1.0f); if (onMove) onMove (grabStart + e.getDistanceFromDragStartX(), true); return; }
        if (onTrackMenu) onTrackMenu (title);
    }
    std::function<void()> onLatencyChange;

    // tp and sn are null on an aux bus strip (no tape track, no sends)
    StripView (const juce::String& name, mdaw::GraphiteStrip& s, InsertRack& ir, mdaw::PlainChannel& ch, TapeTrack* tp, mdaw::SendNode* sn)
        : strip (s), rack (ir), channel (ch), tape (tp), sends (sn)
    {
        using namespace graphite;
        setLookAndFeel (&look());
        const auto& th = theme (model);

        title.setText (name, juce::dontSendNotification);
        title.setJustificationType (juce::Justification::centred);
        title.setFont (juce::FontOptions (13.0f, juce::Font::bold));
        title.setColour (juce::Label::textColourId, th.ink);
        title.addMouseListener (this, false);
        addAndMakeVisible (title);
        addMouseListener (&rightClicks, true);

        auto knob = [this] (std::atomic<float>& v, juce::Colour c, double lo, double hi, double def, const juce::String& tip,
                            std::function<juce::String (double)> fn, double mid = 0.0) -> Knob&
        {
            knobs.push_back (std::make_unique<Knob> (v, c, lo, hi, def, tip, juce::String(), mid));
            knobs.back()->textFn = std::move (fn);
            addAndMakeVisible (*knobs.back());
            return *knobs.back();
        };
        auto sw = [this] (const juce::String& label, std::atomic<bool>& v, juce::Colour c, const juce::String& tip) -> Switch&
        {
            switches.push_back (std::make_unique<Switch> (label, v, c, tip));
            addAndMakeVisible (*switches.back());
            return *switches.back();
        };
        auto offOr = [] (double v, double off) { return v <= off ? juce::String ("Out") : hz (v); };

        // input and filters
        knob (s.inputDb, th.inputCap, -20, 20, 0, "Input gain", db);
        sw (juce::CharPointer_UTF8 ("\xc3\x98"), s.phase, yellow, "Phase invert");
        knob (s.hpfHz, th.filterCap, 0, 350, 0, "High-pass filter, 18 dB/oct (fully left = out)", [offOr] (double v) { return offOr (v, 15.9); }, 80);
        knob (s.lpfHz, th.filterCap, 2900, 22000, 22000, "Low-pass filter, 12 dB/oct (fully right = out)",
              [] (double v) { return v >= 21999 ? juce::String ("Out") : graphite::hz (v); }, 9000);
        // the filters switch out at the ends of their travel
        knobs[1]->onValueChange = [this] { strip.hpfHz = knobs[1]->getValue() < 16.0 ? 0.0f : (float) knobs[1]->getValue(); };
        knobs[2]->onValueChange = [this] { strip.lpfHz = knobs[2]->getValue() >= 21999 ? 0.0f : (float) knobs[2]->getValue(); };
        knobs[2]->setValue (s.lpfHz.load() <= 0 ? 22000.0 : s.lpfHz.load(), juce::dontSendNotification);

        // dynamics
        sw ("DYN", s.dynIn, yellow, "Dynamics in");
        sw ("FST", s.compFast, yellow, "Compressor fast attack");
        sw ("PRE", s.dynPreEq, yellow, "Dynamics before the EQ (off: after)");
        knob (s.compRatio, th.dynCap, 1, 20, 1, "Compressor ratio (fully left = off, fully right = limit)",
              [] (double v) { return v < 1.05 ? juce::String ("Off") : v > 19.5 ? juce::String ("Limit") : juce::String (v, 1) + ":1"; }, 4);
        knob (s.compThreshDb, th.dynCap, -30, 10, 0, "Compressor threshold", db);
        knob (s.compReleaseS, th.dynCap, 0.1, 4, 0.3, "Compressor release", [] (double v) { return juce::String (v, 2) + " s"; }, 0.6);
        knob (s.gateThreshDb, th.gateCap, -80, 0, -80, "Gate / expander threshold (fully left = off)",
              [] (double v) { return v < -79.5 ? juce::String ("Off") : graphite::db (v); });
        knob (s.gateRangeDb, th.gateCap, 0, 40, 20, "Gate range", [] (double v) { return juce::String (v, 0) + " dB"; });
        knob (s.gateReleaseS, th.gateCap, 0.05, 4, 0.2, "Gate release", [] (double v) { return juce::String (v, 2) + " s"; }, 0.4);
        sw ("EXP", s.expander, green, "Expander (2:1) instead of gate");

        // EQ
        sw ("EQ", s.eqIn, yellow, "EQ in");
        auto& hard = sw ("E", dummy, black, "EQ voicing: Soft (broad, gentle) or Hard (steeper, gain-dependent Q, bell switches)");
        hard.setToggleState (s.voicing.load() == mdaw::GraphiteStrip::hard, juce::dontSendNotification);
        hard.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff0c0c0d));
        hard.setColour (juce::TextButton::textColourOnId, juce::Colours::white);
        hard.onChange = [this, &hard] { strip.voicing = hard.getToggleState() ? mdaw::GraphiteStrip::hard : mdaw::GraphiteStrip::soft; updateHardLabel (hard); };
        updateHardLabel (hard);
        sw ("BEL", s.hfBell, red, "HF bell (Hard voicing)");
        sw ("BEL", s.lfBell, brown, "LF bell (Hard voicing)");
        knob (s.hfDb, th.hfCap, -16, 16, 0, "HF gain", db);
        knob (s.hfHz, th.hfCap, 1500, 16000, 10000, "HF frequency", hz, 6000);
        knob (s.hmfDb, th.hmfCap, -16, 16, 0, "HMF gain", db);
        knob (s.hmfHz, th.hmfCap, 600, 7000, 3000, "HMF frequency", hz, 2500);
        knob (s.hmfQ, th.hmfCap, 0.5, 2.5, 1, "HMF Q", [] (double v) { return "Q " + juce::String (v, 2); });
        knob (s.lmfDb, th.lmfCap, -16, 16, 0, "LMF gain", db);
        knob (s.lmfHz, th.lmfCap, 200, 2500, 600, "LMF frequency", hz, 800);
        knob (s.lmfQ, th.lmfCap, 0.5, 2.5, 1, "LMF Q", [] (double v) { return "Q " + juce::String (v, 2); });
        knob (s.lfDb, th.lfCap, -16, 16, 0, "LF gain", db);
        knob (s.lfHz, th.lfCap, 30, 450, 100, "LF frequency", hz, 120);

        // inserts
        for (int i = 0; i < InsertRack::kSlots; ++i)
        {
            auto& b = slotButtons[(size_t) i];
            b.setTooltip ("Insert " + juce::String (i + 1) + ": click to load a VST3, NAM or IR");
            b.onClick = [this, i] { if (onInsert) onInsert (rack, i, slotButtons[(size_t) i]); };
            addAndMakeVisible (b);
        }
        refreshInserts();

        // aux sends: level knobs, and switches that take a send from before the fader
        if (sn != nullptr)
            for (int k = 0; k < mdaw::SendNode::kKnobs; ++k)
                knob (sn->levelDb[(size_t) k], th.auxCap, -90, 6, -90, "Aux " + juce::String (k + 1) + " send (fully left = off)",
                      [] (double v) { return v <= -89.5 ? juce::String ("Off") : graphite::db (v); }, -12);
        if (sn != nullptr)
            for (int k = 0; k < mdaw::SendNode::kKnobs; ++k)
                sw (juce::String (k + 1), sn->pre[(size_t) k], yellow, "Aux " + juce::String (k + 1) + " send before the fader (off: after)");

        // tape, mute, pan, fader
        arm.setClickingTogglesState (true);
        armFlag = tp != nullptr ? &tp->armed : nullptr;
        arm.setToggleState (tp != nullptr && tp->armed.load(), juce::dontSendNotification);
        // REC, SOLO and CUT are console keys: light grey caps in a black bezel, lit when on
        for (auto* k : { &arm, &solo, &mute }) k->getProperties().set ("key", true);
        arm.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffe0473a));
        arm.setColour (juce::TextButton::textColourOffId, juce::Colour (0xff9a2a22));
        arm.setColour (juce::TextButton::textColourOnId, juce::Colours::white);
        arm.setTooltip ("Record-arm this track");
        arm.onClick = [this] { if (armFlag != nullptr) *armFlag = arm.getToggleState(); };
        if (tp != nullptr) addAndMakeVisible (arm);
        // DIR: direct monitoring, the input straight from the interface to the monitors before the console
        dirFlag = tp != nullptr ? &tp->direct : nullptr;
        dir.setClickingTogglesState (true);
        dir.setToggleState (tp != nullptr && tp->direct.load(), juce::dontSendNotification);
        dir.getProperties().set ("key", true);
        dir.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff2f8fd0));
        dir.setColour (juce::TextButton::textColourOffId, juce::Colour (0xff1f5f8a));
        dir.setColour (juce::TextButton::textColourOnId, juce::Colours::white);
        dir.setTooltip ("DIR: direct monitoring. You hear this input straight from the interface, before the DAW: no plugin "
                        "delay, inserts, EQ, dynamics, fader, bus or master, only the interface's converter and buffer time "
                        "(smaller buffers are quicker). REC still prints it to the Reel. Off: the input is heard through "
                        "the console only while the track is armed.");
        dir.onClick = [this] { if (dirFlag != nullptr) *dirFlag = dir.getToggleState(); };
        if (tp != nullptr) addAndMakeVisible (dir);
        mute.setClickingTogglesState (true);
        mute.setToggleState (ch.mute.load(), juce::dontSendNotification);
        mute.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffd8402f));
        mute.setColour (juce::TextButton::textColourOffId, juce::Colour (0xffb3261a));
        mute.setColour (juce::TextButton::textColourOnId, juce::Colours::white);
        mute.setTooltip ("Cut (mute)");
        mute.onClick = [this] { channel.mute = mute.getToggleState(); };
        addAndMakeVisible (mute);
        solo.setClickingTogglesState (true);
        solo.setToggleState (ch.solo.load(), juce::dontSendNotification);
        solo.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xfff2cf4a));
        solo.setColour (juce::TextButton::textColourOffId, juce::Colour (0xff1c1c1e));
        solo.setColour (juce::TextButton::textColourOnId, juce::Colours::black);
        solo.setTooltip (juce::String (juce::CharPointer_UTF8 ("Solo: hear only what is soloed. A soloed track keeps the aux buses it sends to (its reverb stays); a soloed aux bus keeps the tracks that feed it. Phase invert is the \xc3\x98 button at the top.")));
        solo.onClick = [this] { channel.setSolo (solo.getToggleState()); };
        addAndMakeVisible (solo);
        sendsOnly.setClickingTogglesState (true);
        sendsOnly.setToggleState (ch.sendsOnly.load(), juce::dontSendNotification);
        sendsOnly.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff3d8fd1));
        sendsOnly.setColour (juce::TextButton::textColourOnId, juce::Colours::white);
        sendsOnly.setTooltip ("Sends only: the track leaves the mix (and its direct-out jack) but still feeds its aux sends, "
                              "pre and post fader. For a track you only want heard through a reverb, a cue mix or a parallel bus.");
        sendsOnly.onClick = [this] { channel.sendsOnly = sendsOnly.getToggleState(); };
        if (sn != nullptr) addAndMakeVisible (sendsOnly);
        sendsB.setTooltip ("All eight sends and the group assign keys: each send's level, before or after the fader, the bus it goes to by name, and which buses take the whole track as a group");
        sendsB.onClick = [this] { showSends(); };
        sendsB.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffe9a33a));
        sendsB.setColour (juce::TextButton::textColourOnId, juce::Colours::black);
        if (sn != nullptr) addAndMakeVisible (sendsB);

        if (model == mdaw::GraphiteStrip::evenlode95)
        {
            sw ("PK", s.compPeak, yellow, "The compressor listens to peaks, with a hard knee (off: to the average level, with a soft knee)");
            knob (s.gateHoldS, th.gateCap, 0, 4, 0.02, "Gate hold: how long it stays open after the sound falls away", [] (double v) { return juce::String (v, 2) + " s"; }, 0.5);
        }
        knob (ch.pan, th.panCap, -1, 1, 0, "Pan", [] (double v) {
            return std::abs (v) < 0.005 ? juce::String ("C") : (v < 0 ? "L" : "R") + juce::String ((int) std::round (std::abs (v) * 100)); });
        panKnob = knobs.back().get();

        knobLabels = { "IN", "HPF", "LPF", "RATIO", "THR", "REL", "GATE", "RNG", "REL",
                       "HF", "FREQ", "HMF", "FREQ", "Q", "LMF", "FREQ", "Q", "LF", "FREQ" };
        if (sn != nullptr) knobLabels.addArray (juce::StringArray { "AUX 1", "AUX 2", "AUX 3", "AUX 4" });
        if (model == mdaw::GraphiteStrip::evenlode95) knobLabels.add ("HOLD");
        knobLabels.add ("PAN");
        jassert (knobLabels.size() == (int) knobs.size());

        fader.setSliderStyle (juce::Slider::LinearVertical);
        fader.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 46, 16);
        fader.setRange (-90.0, 10.0, 0.1); fader.setSkewFactorFromMidPoint (-12.0);
        fader.setValue (ch.faderDb.load(), juce::dontSendNotification); fader.setDoubleClickReturnValue (true, 0.0);
        fader.setColour (juce::Slider::thumbColourId, juce::Colour (0xffe2e0d8));
        fader.setColour (juce::Slider::trackColourId, juce::Colour (0xff101113));
        fader.setColour (juce::Slider::backgroundColourId, juce::Colour (0xff101113));
        fader.setTooltip ("Fader (dB)");
        fader.onValueChange = [this] { channel.faderDb = (float) fader.getValue(); };
        addAndMakeVisible (fader);
        if (model == mdaw::GraphiteStrip::cumberland57)
        {
            weightSw = std::make_unique<Switch> ("PUSH", s.weight, juce::Colour (0xffe9a33a),
                                                 "Push: 6 dB more into the tubes and 6 dB less after them, for a thicker sound at the same loudness");
            addAndMakeVisible (*weightSw);
        }
        if (model == mdaw::GraphiteStrip::marlow73)
        {
            lineSw = std::make_unique<Switch> ("LINE", s.lineIn, juce::Colour (0xffd9c79a),
                                               "Input: MIC (off) goes through the mic transformer and its colour; LINE (on) skips it, cleaner and lighter");
            addAndMakeVisible (*lineSw);
            weightSw = std::make_unique<Switch> ("DRIVE", s.weight, juce::Colour (0xffd8752f),
                                                 "Drive: 6 dB more into the preamp and its transformer and 6 dB less after, more colour at the same loudness");
            addAndMakeVisible (*weightSw);
        }
        if (model == mdaw::GraphiteStrip::ridgeline16)
        {
            weightSw = std::make_unique<Switch> ("WEIGHT", s.weight, juce::Colour (0xffd8752f),
                                                 "Weight: the input transformer pushed harder, a firmer low end and more punch when driven");
            addAndMakeVisible (*weightSw);
        }
        if (model == mdaw::GraphiteStrip::northgate12)
        {
            // the lustre box: an outboard presence box patched into the channel, out until a point is chosen
            lustreSel = std::make_unique<Knob> (s.lustre, juce::Colour(), 0, 4, 0,
                                                "Lustre box: a presence box patched into this channel. Out, or a broad lift (or cut) at 2.7, 3.5, 8 or 10 kHz");
            lustreSel->setRange (0, 4, 1);
            lustreSel->textFn = [] (double v)
            {
                const int i = (int) std::lround (v);
                return i <= 0 ? juce::String ("Out") : graphite::hz (mdaw::GraphiteStrip::kLustreHz[(size_t) i - 1]);
            };
            lustreAmt = std::make_unique<Knob> (s.lustreDb, juce::Colour(), -10, 10, 4, "Lustre box: how much it lifts (or cuts)");
            lustreAmt->textFn = graphite::db;
            for (auto* k : { lustreSel.get(), lustreAmt.get() }) addAndMakeVisible (*k);
        }
        applyModel();
    }

    ~StripView() override { removeMouseListener (&rightClicks); setLookAndFeel (nullptr); }

    void refreshInserts()
    {
        const auto& u = rack.units();
        for (int i = 0; i < InsertRack::kSlots; ++i)
        {
            auto& b = slotButtons[(size_t) i];
            auto& unit = u[(size_t) i];
            b.setButtonText (unit == nullptr ? juce::String ("-") : unit->kind() + " " + unit->name());
            b.setColour (juce::TextButton::buttonColourId, unit == nullptr ? juce::Colour (0xff1d1f22)
                                                         : unit->bypassed.load() ? juce::Colour (0xff4a4030) : juce::Colour (0xff2f5a8a));
        }
    }

    // the knobs, keys and fader follow what they control when something else moved it (automation playing, a paste)
    void syncControls()
    {
        for (auto& k : knobs)
        {
            if (k == nullptr || ! k->isVisible() || k->isMouseButtonDown()) continue;
            const double v = k->getRange().clipValue ((double) k->value.load());
            if (std::abs (k->getValue() - v) > 1.0e-6 * std::max (1.0, std::abs (v))) k->setValue (v, juce::dontSendNotification);
        }
        for (auto& sw : switches)
            if (sw != nullptr && sw->getToggleState() != sw->value.load()) sw->setToggleState (sw->value.load(), juce::dontSendNotification);
        for (auto* sw : { weightSw.get(), lineSw.get() })
            if (sw != nullptr && sw->getToggleState() != sw->value.load()) sw->setToggleState (sw->value.load(), juce::dontSendNotification);
        if (! fader.isMouseButtonDown() && std::abs (fader.getValue() - fader.getRange().clipValue (channel.faderDb.load())) > 1.0e-4)
            fader.setValue (channel.faderDb.load(), juce::dontSendNotification);
        for (auto* r : { midRing.get(), lowRing.get() }) if (r != nullptr && r->current() != r->shown) r->repaint();
        for (auto* k : { lustreSel.get(), lustreAmt.get() })
            if (k != nullptr && ! k->isMouseButtonDown() && std::abs (k->getValue() - k->getRange().clipValue (k->value.load())) > 1.0e-6)
                k->setValue (k->value.load(), juce::dontSendNotification);
    }
    int syncCount = 0;
    juce::uint32 shownColour = 0;

    void tick()
    {
        level = std::max (channel.meter.load(), level * 0.85f);
        if (hasTape) scribble.refresh();   // renamed on the reel, or by an undo
        if (solo.getToggleState() != channel.solo.load()) solo.setToggleState (channel.solo.load(), juce::dontSendNotification);
        if (mute.getToggleState() != channel.mute.load()) mute.setToggleState (channel.mute.load(), juce::dontSendNotification);
        if (sendsOnly.getToggleState() != channel.sendsOnly.load()) sendsOnly.setToggleState (channel.sendsOnly.load(), juce::dontSendNotification);
        if (++syncCount % 3 == 0) syncControls();
        if (trackColour)
            if (const auto c = trackColour(); c != shownColour) { shownColour = c; repaint(); }
        if (getRoute)   // the 1-8 key lights while the track is assigned to a group
        {
            const auto r = getRoute();
            const bool grouped = (r & 0xffu) != 0;
            if (grouped != sendsB.getToggleState())
            {
                sendsB.setToggleState (grouped, juce::dontSendNotification);
                sendsB.setButtonText (grouped ? "GRP" : "1-8");
            }
        }
        if (armFlag != nullptr && arm.getToggleState() != armFlag->load()) arm.setToggleState (armFlag->load(), juce::dontSendNotification);
        if (dirFlag != nullptr && dir.getToggleState() != dirFlag->load()) dir.setToggleState (dirFlag->load(), juce::dontSendNotification);
        compGr = std::max (strip.compGrDb.load(), compGr * 0.8f);
        gateGr = std::max (strip.gateGrDb.load(), gateGr * 0.8f);
        repaint (meterArea); repaint (grArea);
        if (! vuArea.isEmpty())   // VU ballistics: about 300 ms to get there, 0 VU = -18 dBFS
        {
            const float target = (channel.meter.load() > 1.0e-5f ? 20.0f * std::log10 (channel.meter.load()) : -90.0f) + 18.0f;
            const float before = vuDb;
            vuDb += (std::max (-24.0f, target) - vuDb) * 0.22f;
            if (std::abs (vuDb - before) > 0.02f) repaint (vuArea);
        }
    }

    void paint (juce::Graphics& g) override
    {
        using namespace graphite;
        const auto& th = theme (model);
        if (backdrop.getWidth() != getWidth() || backdrop.getHeight() != getHeight())
        {
            backdrop = juce::Image (juce::Image::ARGB, std::max (1, getWidth()), std::max (1, getHeight()), true, juce::SoftwareImageType());
            juce::Graphics bg (backdrop);
            auto b = getLocalBounds().toFloat().reduced (1);
            bg.setGradientFill (juce::ColourGradient (th.panelTop, 0, b.getY(), th.panelBottom, 0, b.getBottom(), false));
            bg.fillRoundedRectangle (b, 3);
            bg.reduceClipRegion (b.toNearestInt());
            paintWear (bg, b, th.wear, title.getText().hashCode64() + model * 7919);
            if (model == mdaw::GraphiteStrip::cumberland57) paintBrass (bg, b);
            if (model == mdaw::GraphiteStrip::evenlode95) paintNickel (bg, b);
            for (const auto& k : dials) knobart::dropShadow (bg, k);
            bg.setColour (th.edge); bg.drawRoundedRectangle (b, 3, 1);
        }
        g.drawImageAt (backdrop, 0, 0);
        if (shownColour != 0)
        {
            const auto c = juce::Colour (shownColour);
            const auto band = title.getBounds().toFloat().withX (2.0f).withWidth ((float) getWidth() - 4.0f).reduced (0.0f, 1.0f);
            g.setColour (c.withAlpha (0.55f)); g.fillRoundedRectangle (band, 2.0f);
            g.setColour (c); g.fillRect (band.withHeight (3.0f).withY (band.getY() - 1.0f));
        }

        g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
        for (auto& [r, label] : headers)
        {
            g.setColour (th.header.withAlpha (0.85f)); g.fillRect (r);
            g.setColour (th.ink); g.drawText (label, r, juce::Justification::centred);
        }
        // the legend round each knob, drawn as shapes so it stays sharp at any zoom (and skipped when only a meter moves)
        const float a0 = juce::MathConstants<float>::pi * 1.2f, a1 = juce::MathConstants<float>::pi * 2.8f;   // JUCE's rotary range
        for (const auto& k : dials)
            if (g.clipRegionIntersects (k.expanded (4.0f).getSmallestIntegerContainer())) knobart::scaleMarks (g, k, th.ink, a0, a1, k.getWidth() > (float) smallKnob (knobPx));
        g.setColour (th.ink.withAlpha (0.92f));
        g.setFont (juce::FontOptions (9.5f, juce::Font::bold));
        for (const auto& [r, label] : knobText)
            if (g.clipRegionIntersects (r)) g.drawFittedText (label, r, juce::Justification::centred, 1, 0.8f);

        // gain reduction: comp (yellow) and gate (green), 0 to 20 dB down
        if (! grArea.isEmpty()) {
        g.setColour (juce::Colour (0xff101113)); g.fillRect (grArea);
        auto gr = grArea.toFloat().reduced (1);
        auto top = gr.removeFromTop (gr.getHeight() * 0.5f);
        g.setColour (yellow); g.fillRect (top.withWidth (top.getWidth() * juce::jlimit (0.0f, 1.0f, compGr / 20.0f)));
        g.setColour (green);  g.fillRect (gr.withWidth (gr.getWidth() * juce::jlimit (0.0f, 1.0f, gateGr / 20.0f)));
        }

        paintVu (g);
        g.setColour (juce::Colour (0xff101113)); g.fillRect (meterArea);
        const float d = level > 0 ? 20.0f * std::log10 (level) : -90.0f;
        const float k = juce::jlimit (0.0f, 1.0f, (d + 60.0f) / 66.0f);
        auto m = meterArea.toFloat(); auto lit = m.removeFromBottom (m.getHeight() * k);
        g.setColour (d > -0.1f ? red : d > -12.0f ? yellow : green);
        g.fillRect (lit);
    }

    // The knobs take the room there is: the largest size at which everything on the strip fits. The fader always keeps
    // kMinFader, and gets a share of any height beyond that. Bus strips are sized as if they had sends too, so their
    // knobs match the channels' and their fader is longer.
    static constexpr int kMinKnob = 18, kMaxKnob = 35;
    static constexpr int faderFor (int size) { return kMinFader + 4 * std::max (0, size - 26); }
    int knobSize() const { return knobPx; }
    // where things ended up, for the layout test
    const std::vector<juce::Rectangle<float>>& knobSquares() const { return dials; }
    const std::vector<std::pair<juce::Rectangle<int>, juce::String>>& knobLegends() const { return knobText; }
    const std::vector<std::pair<juce::Rectangle<int>, juce::String>>& sectionHeaders() const { return headers; }

    void resized() override
    {
        knobPx = kMaxKnob;
        while (knobPx > kMinKnob && layOut (knobPx, false) < faderFor (knobPx)) --knobPx;
        layOut (knobPx, true);
        backdrop = {};   // the knobs' shadows are part of it
    }

private:
    // Lays the strip out with knobs of about `size` across, and returns the height left for the fader. With place false
    // it only measures.
    int layOut (int size, bool place)
    {
        const int lab = 10, top = 2;                                       // a label's height, and room for the scale above a knob
        const int mid = juce::roundToInt ((float) size * 0.88f), small = smallKnob (size);
        if (place) { headers.clear(); knobText.clear(); dials.clear(); grArea = {}; }
        auto r = getLocalBounds().reduced (4, 3);
        auto take = [&] (int h) { return r.removeFromTop (std::min (h, r.getHeight())); };
        int used = 0;                                                      // counted apart from r, which stops at nothing
        auto row = [&] (int h) { used += h; return take (h); };
        auto put = [&] (juce::Component& c, juce::Rectangle<int> b) { if (place) c.setBounds (b); };
        auto header = [&] (const juce::String& s) { auto h = row (12); if (place) headers.push_back ({ h, s }); row (1); };
        // a knob d across, centred on (cx, cy)
        auto dial = [&] (size_t k, int d, int cx, int cy)
        {
            if (! place) return;
            const juce::Rectangle<int> b (cx - d / 2, cy - d / 2, d, d);
            knobs[k]->setBounds (b);
            dials.push_back (b.toFloat());
        };
        auto text = [&] (size_t k, juce::Rectangle<int> b) { if (place) knobText.push_back ({ b, knobLabels[(int) k] }); };
        // the ones this console has; the rest are put away
        auto have = [&] (std::initializer_list<size_t> ks)
        {
            std::vector<size_t> on;
            for (auto k : ks) { if (shownK (k)) on.push_back (k); else put (*knobs[k], {}); }
            return on;
        };
        // a row of knobs side by side, each with its label under it. One on its own gets to be larger.
        auto knobRow = [&] (std::initializer_list<size_t> ks, int d)
        {
            const auto on = have (ks);
            if (on.empty()) return;
            const int n = (int) on.size(), w = r.getWidth() / n;
            d = n == 1 ? juce::roundToInt ((float) d * 1.25f) : std::min (d, w - 1);
            auto line = row (top + d + lab);
            for (int i = 0; i < n; ++i)
            {
                const int cx = line.getX() + w * i + w / 2;
                dial (on[(size_t) i], d, cx, line.getY() + top + d / 2);
                // the outer labels may use the strip's margin
                auto b = juce::Rectangle<int> (line.getX() + w * i, line.getY() + top + d, w, lab);
                if (n > 2 && i == 0) b.setLeft (b.getX() - 3);
                if (n > 2 && i == n - 1) b.setRight (b.getRight() + 3);
                text (on[(size_t) i], b);
            }
        };
        // an EQ band: gain and frequency side by side, with the Q knob (or the bell key) in the corner between them
        auto band = [&] (size_t gain, size_t freq, int q, int bell)
        {
            const bool key = bell >= 0 && shownS ((size_t) bell), third = q >= 0 && shownK ((size_t) q);
            if (bell >= 0 && ! key) put (*switches[(size_t) bell], {});
            if (q >= 0 && ! third) put (*knobs[(size_t) q], {});
            if ((! key && ! third) || ! shownK (gain) || ! shownK (freq))
            {
                knobRow ({ gain, freq }, size);
                if (! key) return;
                put (*switches[(size_t) bell], row (13).withSizeKeepingCentre (24, 12));
                return;
            }
            const float dx = (float) r.getWidth() * 0.25f, reach = (float) (size + small) * 0.5f;
            const int down = third ? std::max (size / 3, juce::roundToInt (std::sqrt (std::max (0.0f, reach * reach - dx * dx)))) : 0;
            const int high = third ? size / 2 + down + small / 2 + lab : size + lab + 1;
            auto line = row (top + high);
            const int cx = line.getCentreX(), cy = line.getY() + top + size / 2, side = (line.getWidth() - (third ? small : 22)) / 2;
            dial (gain, size, line.getX() + line.getWidth() / 4, cy);
            dial (freq, size, line.getX() + line.getWidth() * 3 / 4, cy);
            const int ly = line.getY() + top + size;
            text (gain, { line.getX() - 1, ly, side + 1, lab });
            text (freq, { line.getRight() - side, ly, side + 1, lab });
            if (third)
            {
                dial ((size_t) q, small, cx, cy + down);
                text ((size_t) q, { cx - 12, cy + down + small / 2, 24, lab });
            }
            else put (*switches[(size_t) bell], { cx - 11, ly - 1, 22, 12 });
        };
        auto switchRow = [&] (std::initializer_list<size_t> ks)
        {
            std::vector<size_t> on;
            for (auto k : ks) { if (shownS (k)) on.push_back (k); else put (*switches[k], {}); }
            if (on.empty()) return;
            auto line = row (16);
            const int w = line.getWidth() / (int) on.size();
            for (auto k : on) put (*switches[k], line.removeFromLeft (w).reduced (1, 0));
            row (2);
        };

        if (inputText)
        {   // the number on the left, the input on the right
            auto t = row (18);
            put (title, t.removeFromLeft (24));
            put (inputB, t.reduced (0, 1));
        }
        else put (title, row (18));
        if (place) vuArea = {};
        if (model == mdaw::GraphiteStrip::ridgeline16 || model == mdaw::GraphiteStrip::cumberland57) { auto v = row (30).reduced (2, 0); if (place) vuArea = v; row (3); }

        {
            // the input gain, the strip's largest knob, with the phase key beside it
            const int d = juce::roundToInt ((float) size * 1.2f);
            auto line = row (top + d + lab);
            dial (0, d, line.getX() + d / 2 + 1, line.getY() + top + d / 2);
            text (0, { line.getX(), line.getY() + top + d, d + 2, lab });
            put (*switches[0], line.withLeft (line.getX() + d + 4).withSizeKeepingCentre (24, 16));
        }
        if (lineSw != nullptr && weightSw != nullptr)
        {
            auto r = row (16).reduced (4, 0);
            put (*lineSw, r.removeFromLeft (r.getWidth() / 2).reduced (2, 0));
            put (*weightSw, r.reduced (2, 0)); row (2);
        }
        else if (weightSw != nullptr) { put (*weightSw, row (16).reduced (8, 0)); row (2); }
        knobRow ({ 1, 2 }, mid);                       // filters

        if (shownS (1)) header (dynHeader);
        const bool wide = model == mdaw::GraphiteStrip::evenlode95;
        if (wide) switchRow ({ 1, 2, switches.size() - 1, 3 }); else switchRow ({ 1, 2, 3 });
        if (shownK (5))                                // gain reduction, with the expander key beside it
        {
            auto line = row (13);
            if (shownS (4)) put (*switches[4], line.removeFromRight (28).withTrimmedLeft (3)); else put (*switches[4], {});
            if (place) grArea = line.reduced (1, 2);
        }
        else put (*switches[4], {});
        if (shownK (6)) knobRow ({ 3, 4, 5 }, mid);    // ratio, threshold, release
        else { knobRow ({ 3, 4 }, mid); knobRow ({ 5 }, mid); }   // Northgate has no gate, so its limiter spreads out
        if (wide) { knobRow ({ 6, 7 }, mid); knobRow ({ knobs.size() - 2, 8 }, mid); }
        else knobRow ({ 6, 7, 8 }, mid);                    // gate threshold, range, release

        header (eqHeader);
        switchRow ({ 5, 6 });                          // EQ in, voicing
        band (9, 10, -1, 7);                           // HF
        band (11, 12, 13, -1);                         // HMF
        if (midRing != nullptr)                        // Marlow: double knobs, the frequency ring round the gain knob
        {
            for (auto [ring, gain, freq, name] : { std::tuple { midRing.get(), (size_t) 14, (size_t) 15, "MID" },
                                                   std::tuple { lowRing.get(), (size_t) 17, (size_t) 18, "LOW" } })
            {
                put (*knobs[freq], {}); put (*knobs[16], {});
                const int d = std::min (r.getWidth() - 2, juce::roundToInt ((float) size * 1.9f));
                const int g = juce::roundToInt ((float) d * 0.5f);
                auto line = row (top + d + lab);
                const int cx = line.getCentreX(), cy = line.getY() + top + d / 2;
                put (*ring, { cx - d / 2, cy - d / 2, d, d });
                ring->inner = (float) g * 0.5f;
                dial (gain, g, cx, cy);
                if (place) knobText.push_back ({ { line.getX(), line.getY() + top + d, line.getWidth(), lab }, juce::String (name) + "  dB / Hz" });
            }
        }
        else
        {
            band (14, 15, 16, -1);                     // LMF
            band (17, 18, -1, 8);                      // LF
        }
        if (lustreSel != nullptr)                      // Northgate's lustre box, under its tone
        {
            header ("LUSTRE");
            const int d = std::min (mid, r.getWidth() / 2 - 1);
            auto line = row (top + d + lab);
            const int w = line.getWidth() / 2;
            int i = 0;
            for (auto* k : { lustreSel.get(), lustreAmt.get() })
            {
                const int cx = line.getX() + w * i + w / 2, cy = line.getY() + top + d / 2;
                const juce::Rectangle<int> b (cx - d / 2, cy - d / 2, d, d);
                put (*k, b);
                if (place) { dials.push_back (b.toFloat()); knobText.push_back ({ { line.getX() + w * i, line.getY() + top + d, w, lab }, i == 0 ? "POINT" : "LIFT" }); }
                ++i;
            }
        }

        header (insertsHeader);
        for (auto& b : slotButtons) { put (b, row (16).reduced (1, 0)); row (2); }
        if (sends != nullptr)
        {
            header ("SENDS");
            knobRow ({ 19, 20 }, mid);
            knobRow ({ 21, 22 }, mid);
            switchRow ({ 9, 10, 11, 12 });
            {
                auto line = row (16);
                put (sendsB, line.removeFromRight (line.getWidth() * 2 / 5).reduced (1, 0));
                put (sendsOnly, line.reduced (2, 0));
            }
            row (2);
        }
        else if (! place) used += 13 + 2 * (top + mid + lab) + 2 * 18;     // as tall as if it had them
        {
            // SOLO over CUT in a black bezel block (REC beside them on tape tracks), the pan knob under them
            auto keys = row (42).reduced (2, 1);
            if (arm.isVisible())
            {
                auto col = keys.removeFromLeft (std::max (28, keys.getWidth() / 3));
                keys.removeFromLeft (2);
                if (dir.isVisible())
                {
                    put (arm, col.removeFromTop (col.getHeight() / 2).withTrimmedBottom (1));
                    put (dir, col.withTrimmedTop (1));
                }
                else put (arm, col);
            }
            put (solo, keys.removeFromTop (keys.getHeight() / 2).withTrimmedBottom (1));
            put (mute, keys.withTrimmedTop (1));
            const auto pan = knobs.size() - 1;
            auto line = row (top + mid + lab);
            dial (pan, mid, line.getCentreX(), line.getY() + top + mid / 2);
            text (pan, line.removeFromBottom (lab));
        }
        row (2);
        const int left = getHeight() - 6 - used - (hasTape || ! place ? kTape + 2 : 0);
        if (! place) return left;
        if (hasTape) { scribble.setBounds (r.removeFromBottom (kTape)); r.removeFromBottom (2); }
        meterArea = r.removeFromRight (6).withTrimmedBottom (20);
        fader.setBounds (r);
        if (fader.isRotary())                          // Northgate's rotary fader is a knob too
        {
            const auto f = graphite::look().getSliderLayout (fader).sliderBounds.toFloat().translated ((float) r.getX(), (float) r.getY());
            const float d = std::min (f.getWidth(), f.getHeight());
            dials.push_back (juce::Rectangle<float> (d, d).withCentre (f.getCentre()));
        }
        return left;
    }
    int knobPx = kMaxKnob;
    static int smallKnob (int size) { return juce::roundToInt ((float) size * 0.72f); }   // the Q knobs

public:

private:
    mdaw::GraphiteStrip& strip;
    const int model = juce::jlimit (0, mdaw::GraphiteStrip::kModels - 1, strip.model.load());
    std::vector<bool> knobOff, switchOff;   // parts this console doesn't have
    juce::String dynHeader = "DYNAMICS", eqHeader = "EQ", insertsHeader = "INSERTS";
    juce::Image backdrop;                   // the worn panel, drawn once per size

    // the console's own layout of the same controls: what it lacks is hidden, its names and its steps are shown
    void applyModel()
    {
        using M = mdaw::GraphiteStrip;
        knobOff.assign (knobs.size(), false); switchOff.assign (switches.size(), false);
        auto hideK = [this] (std::initializer_list<int> ks) { for (int k : ks) { knobOff[(size_t) k] = true; knobs[(size_t) k]->setVisible (false); } };
        auto hideS = [this] (std::initializer_list<int> ks) { for (int k : ks) { switchOff[(size_t) k] = true; switches[(size_t) k]->setVisible (false); } };
        auto label = [this] (int k, const juce::String& t) { knobLabels.set (k, t); };
        // knobs: 0 in, 1 hpf, 2 lpf, 3 ratio, 4 thresh, 5 rel, 6 gate, 7 range, 8 g rel, 9 hf, 10 hf Hz, 11 hmf, 12 hmf Hz,
        // 13 hmf Q, 14 lmf, 15 lmf Hz, 16 lmf Q, 17 lf, 18 lf Hz. Switches: 0 phase, 1 dyn, 2 fast, 3 pre, 4 exp, 5 eq,
        // 6 voicing, 7 hf bell, 8 lf bell
        const auto& th = graphite::theme (model);
        for (auto& k : knobs) { k->getProperties().set ("knob", th.knobStyle); k->round = true; }
        for (auto* k : { lustreSel.get(), lustreAmt.get() })
            if (k != nullptr) { k->getProperties().set ("knob", th.knobStyle); k->round = true; k->setColour (juce::Slider::rotarySliderFillColourId, th.panCap); }
        if (model == M::albionA)
        {
            hideK ({ 3, 4, 5, 6, 7, 8, 13, 16 }); hideS ({ 1, 2, 3, 4, 6, 7, 8 });
            label (9, "HIGH"); label (11, "HI MID"); label (14, "LO MID"); label (17, "LOW");
            eqHeader = "EQUALISER";
        }
        else if (model == M::northgate12)
        {
            hideK ({ 6, 7, 8, 13, 14, 15, 16 }); hideS ({ 3, 4, 6, 7, 8 });
            label (3, "RATIO"); label (4, "LEVEL"); label (5, "RECOV");
            label (9, "TREBLE"); label (11, "PRES"); label (12, "STEP"); label (17, "BASS");
            switches[1]->setButtonText ("LIMIT"); switches[2]->setButtonText ("FAST");
            knobs[12]->textFn = [] (double v) { return graphite::hz (M::nearest (M::kPresenceHz, (float) v)); };
            dynHeader = "LIMITER"; eqHeader = "TONE";
        }
        else if (model == M::marlow73)
        {
            hideK ({ 2, 3, 4, 5, 6, 7, 8, 10, 11, 12, 13, 16 }); hideS ({ 1, 2, 3, 4, 6, 7, 8 });
            label (9, "12K"); label (14, "MID"); label (15, "kHz"); label (17, "LOW"); label (18, "Hz");
            knobs[15]->textFn = [] (double v) { return graphite::hz (M::nearest (M::kMarlowMidHz, (float) v)); };
            // its knob reaches every step (the shared range stopped at 2.5 kHz, so 4.8 and 7.2 kHz were out of reach)
            knobs[15]->setRange (300.0, 8000.0, 0.0); knobs[15]->setSkewFactorFromMidPoint (1600.0);
            knobs[15]->setDoubleClickReturnValue (true, 1600.0);
            knobs[18]->setDoubleClickReturnValue (true, 110.0);
            knobs[18]->textFn = [] (double v) { return graphite::hz (M::nearest (M::kMarlowLfHz, (float) v)); };
            knobs[1]->textFn = [] (double v) { return v < 16 ? juce::String ("Out") : graphite::hz (M::nearest (M::kMarlowHpfHz, (float) v)); };
            // each band a double knob: the frequency is the ring round the gain knob, as on the original
            midRing = std::make_unique<graphite::StepRing> (*knobs[15], std::vector<float> (M::kMarlowMidHz.begin(), M::kMarlowMidHz.end()), th.ink);
            lowRing = std::make_unique<graphite::StepRing> (*knobs[18], std::vector<float> (M::kMarlowLfHz.begin(), M::kMarlowLfHz.end()), th.ink);
            midRing->setTooltip ("Mid frequency: click a number, roll the wheel for one step, or drag round the ring. The knob in the middle is boost and cut");
            lowRing->setTooltip ("Low frequency: click a number, roll the wheel for one step, or drag round the ring. The knob in the middle is boost and cut");
            for (auto* g : { midRing.get(), lowRing.get() }) addAndMakeVisible (*g);
            hideK ({ 15, 18 });   // the frequency knobs live on in the rings
            knobs[14]->setTooltip ("Mid boost and cut (the ring round it picks the frequency)");
            knobs[17]->setTooltip ("Low boost and cut (the ring round it picks the frequency)");
        }
        else if (model == M::ridgeline16)
        {
            hideK ({ 2, 3, 4, 5, 6, 7, 8, 11, 12, 13, 16 }); hideS ({ 1, 2, 3, 4, 6 });
            label (0, "GAIN"); label (9, "HF"); label (10, "kHz"); label (14, "MID"); label (15, "kHz"); label (17, "LF"); label (18, "Hz");
            switches[7]->setButtonText ("PK"); switches[7]->setTooltip ("HF band: peak (on) or shelf");
            switches[8]->setButtonText ("PK"); switches[8]->setTooltip ("LF band: peak (on) or shelf");
            auto stepDb = [] (double v) { float best = 0; for (auto x : M::kRidgeGainDb) if (std::abs (x - v) < std::abs (best - v)) best = x; return graphite::db (best); };
            for (int k : { 9, 14, 17 }) knobs[(size_t) k]->textFn = stepDb;
            knobs[10]->textFn = [] (double v) { return graphite::hz (M::nearest (M::kRidgeHfHz, (float) v)); };
            knobs[15]->textFn = [] (double v) { return graphite::hz (M::nearest (M::kRidgeMidHz, (float) v)); };
            // every step in reach: the shared ranges stopped at 2.5 kHz (mid) and 16 kHz (HF)
            knobs[15]->setRange (150.0, 6000.0, 0.0); knobs[15]->setSkewFactorFromMidPoint (800.0);
            knobs[15]->setDoubleClickReturnValue (true, 800.0);
            knobs[10]->setRange (2000.0, 21000.0, 0.0); knobs[10]->setSkewFactorFromMidPoint (10000.0);
            knobs[10]->setDoubleClickReturnValue (true, 10000.0);
            knobs[18]->textFn = [] (double v) { return graphite::hz (M::nearest (M::kRidgeLfHz, (float) v)); };
            knobs[1]->textFn = [] (double v) { return v < 16 ? juce::String ("Out") : graphite::hz (M::nearest (M::kRidgeHpfHz, (float) v)); };
            knobs[1]->setTooltip ("High-pass filter, 12 dB/oct, stepped 50, 80, 120, 200 Hz (fully left = out)");
            eqHeader = "3-BAND EQ";
            insertsHeader = edition::ridgeline ? "500 SLOTS" : "INSERTS";
        }
        else if (model == M::hartwell80)
        {
            hideK ({ 2, 3, 4, 5, 6, 7, 8 }); hideS ({ 1, 2, 3, 4, 6 });
            label (9, "HF"); label (10, "kHz"); label (11, "HMF"); label (12, "kHz"); label (13, "HI Q");
            label (14, "LMF"); label (15, "kHz"); label (16, "HI Q"); label (17, "LF"); label (18, "Hz");
            switches[7]->setButtonText ("PK"); switches[7]->setTooltip ("HF band: peak (on) or shelf");
            switches[8]->setButtonText ("PK"); switches[8]->setTooltip ("LF band: peak (on) or shelf");
            auto stepDb = [] (double v) { return graphite::db (M::hartStep ((float) v)); };
            for (int k : { 9, 11, 14, 17 }) knobs[(size_t) k]->textFn = stepDb;
            knobs[10]->textFn = [] (double v) { return graphite::hz (M::nearest (M::kHartHfHz, (float) v)); };
            knobs[12]->textFn = [] (double v) { return graphite::hz (M::nearest (M::kHartHmfHz, (float) v)); };
            knobs[15]->textFn = [] (double v) { return graphite::hz (M::nearest (M::kHartLmfHz, (float) v)); };
            knobs[18]->textFn = [] (double v) { return graphite::hz (M::nearest (M::kHartLfHz, (float) v)); };
            auto q = [] (double v) { return juce::String (v >= 1.2 ? "High" : "Low"); };
            knobs[13]->textFn = q; knobs[16]->textFn = q;
            // every step in reach
            knobs[10]->setRange (8000.0, 18000.0, 0.0); knobs[10]->setSkewFactorFromMidPoint (12000.0); knobs[10]->setDoubleClickReturnValue (true, 12000.0);
            knobs[12]->setRange (1200.0, 12000.0, 0.0); knobs[12]->setSkewFactorFromMidPoint (3300.0); knobs[12]->setDoubleClickReturnValue (true, 3300.0);
            knobs[15]->setRange (180.0, 6000.0, 0.0); knobs[15]->setSkewFactorFromMidPoint (700.0); knobs[15]->setDoubleClickReturnValue (true, 700.0);
            knobs[18]->setRange (30.0, 400.0, 0.0); knobs[18]->setSkewFactorFromMidPoint (100.0); knobs[18]->setDoubleClickReturnValue (true, 100.0);
            knobs[1]->textFn = [] (double v) { return v < 16 ? juce::String ("Out") : graphite::hz (M::nearest (M::kHartHpfHz, (float) v)); };
            knobs[1]->setTooltip ("High-pass filter, 18 dB/oct, stepped 45, 70, 160, 360 Hz (fully left = out)");
            eqHeader = "4-BAND EQ";
        }
        else if (model == M::cumberland57)
        {
            hideK ({ 1, 2, 3, 4, 5, 6, 7, 8, 10, 11, 12, 13, 14, 15, 16, 18 }); hideS ({ 1, 2, 3, 4, 6, 7, 8 });
            label (0, "INPUT"); label (9, "HIGH"); label (17, "LOW");
            for (int k : { 9, 17 })
            {
                knobs[(size_t) k]->setRange (-8.0, 8.0, 0.0); knobs[(size_t) k]->setDoubleClickReturnValue (true, 0.0);
                knobs[(size_t) k]->textFn = [] (double v) { return graphite::db (M::cumbStep ((float) v)); };
            }
            knobs[9]->setTooltip ("High: a broad shelf, up to 8 dB either way by 12 kHz, in 2 dB steps");
            knobs[17]->setTooltip ("Low: a broad shelf, up to 8 dB either way by 50 Hz, in 2 dB steps");
            eqHeader = "EQUALIZER";
            const juce::Colour trim (0xff8f7446);   // the keys' edges in dull brass
            for (juce::Component* c : std::initializer_list<juce::Component*> { &sendsOnly, &slotButtons[0], &slotButtons[1], weightSw.get(), &inputB }) c->setColour (juce::ComboBox::outlineColourId, trim);
            for (auto& s : switches) s->setColour (juce::ComboBox::outlineColourId, trim);
            for (juce::TextButton* b : { static_cast<juce::TextButton*> (&sendsOnly), static_cast<juce::TextButton*> (weightSw.get()) }) b->setColour (juce::TextButton::buttonColourId, th.header.brighter (0.15f));
            fader.setColour (juce::Slider::textBoxOutlineColourId, trim);
            fader.setColour (juce::Slider::textBoxTextColourId, th.ink);
        }
        else if (model == M::evenlode95)
        {
            auto range = [this] (int k, double lo, double hi, double mid) { knobs[(size_t) k]->setRange (lo, hi, 0.0); if (mid > 0) knobs[(size_t) k]->setSkewFactorFromMidPoint (mid); };
            for (int k : { 9, 17 }) range (k, -18, 18, 0);
            for (int k : { 11, 14 }) range (k, -20, 20, 0);
            range (10, 1500, 22000, 7000); range (1, 0, 500, 100);
            knobs[12]->textFn = [this] (double v) { return graphite::hz (strip.voicing.load() == M::soft && strip.hfBell.load() ? v * 3 : v); };
            knobs[15]->textFn = [this] (double v) { return graphite::hz (strip.voicing.load() == M::soft && strip.lfBell.load() ? v / 3 : v); };
            switches[2]->setTooltip ("Fast attack: the compressor in 3 ms, the gate in a tenth of one (off: 3 to 30 ms as the music asks, the gate 1.5 ms)");
            switches[6]->setTooltip ("EQ character. TAPER: the mids narrow as you push them further, and the shelves dip a little before they lift. EVEN: the mids keep their width, and the outer bands can be bells");
            updateHardLabel (*switches[6]);
            eqHeader = "EQUALIZER";
        }
        if (model == M::northgate12 || model == M::cumberland57)   // a chunky rotary channel fader
        {
            fader.setSliderStyle (juce::Slider::RotaryVerticalDrag);
            fader.getProperties().set ("knob", th.knobStyle);
            fader.setColour (juce::Slider::rotarySliderFillColourId, model == M::northgate12 ? th.ink : th.filterCap);
        }
        for (auto& b : switches)
        {
            b->setColour (juce::TextButton::buttonColourId, th.header.brighter (0.15f));
            b->setColour (juce::TextButton::textColourOffId, th.ink);
        }
    }
    bool shownK (size_t k) const { return k >= knobOff.size() || ! knobOff[k]; }
    bool shownS (size_t k) const { return k >= switchOff.size() || ! switchOff[k]; }
    InsertRack& rack;
    mdaw::PlainChannel& channel;
    TapeTrack* tape;
    std::atomic<bool>* armFlag = nullptr;
    std::atomic<bool>* dirFlag = nullptr;
    mdaw::SendNode* sends;
    std::atomic<bool> dummy { false };
    juce::Label title;
    bool titleDragging = false, titleClicked = false; int grabStart = 0;
    // a right-click anywhere on the strip opens the track menu, except where something has a menu of its own (the
    // number plate, the scribble strip)
    struct RightClicks final : juce::MouseListener
    {
        StripView& owner;
        explicit RightClicks (StripView& o) : owner (o) {}
        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! e.mods.isPopupMenu() || ! owner.onTrackMenu) return;
            for (auto* c = e.eventComponent; c != nullptr && c != &owner; c = c->getParentComponent())
                if (c == &owner.title || c == &owner.scribble) return;
            juce::Component::SafePointer<StripView> safe (&owner);
            juce::MessageManager::callAsync ([safe] { if (safe != nullptr && safe->onTrackMenu) safe->onTrackMenu (safe->title); });
        }
    } rightClicks { *this };
    graphite::LeftOnly<juce::TextButton> inputB;
    std::function<juce::String()> inputText;
    ScribbleTape scribble;
    bool hasTape = false;
    std::vector<std::unique_ptr<graphite::Knob>> knobs;
    std::vector<std::unique_ptr<graphite::Switch>> switches;
    graphite::Knob* panKnob = nullptr;
    std::array<graphite::LeftOnly<juce::TextButton>, InsertRack::kSlots> slotButtons;
    graphite::LeftOnly<juce::TextButton> arm { "REC" }, dir { "DIR" }, mute { "CUT" }, solo { "SOLO" }, sendsOnly { "SENDS ONLY" }, sendsB { "1-8" };

    // the SENDS panel: all eight sends, each with its bus's name, a level fader and PRE (Umberto, December 23: click a
    // send, see where it goes, a small fader to set it). The first four are the strip's AUX knobs too.
    struct SendsPanel final : juce::Component, private juce::Timer
    {
        mdaw::SendNode& sn;
        std::function<juce::String (int)> busName;
        std::function<void()> onAddBus;
        std::function<juce::uint32()> getRoute;
        std::function<void (juce::uint32)> setRoute;
        struct Row { juce::Label name; juce::Slider level; juce::ToggleButton pre { "PRE" }; juce::TextButton group { "GROUP" }; };
        std::array<Row, mdaw::SendNode::kSends> rows;
        juce::TextButton addBus { "Add a bus" };
        juce::ToggleButton toMix { "Into the main mix" };
        juce::Label head, groupHead;
        static constexpr juce::uint32 kOffMix = 1u << 8;   // as Console::kOffMix
        explicit SendsPanel (mdaw::SendNode& s, std::function<juce::String (int)> names, std::function<void()> add,
                             std::function<juce::uint32()> getR = {}, std::function<void (juce::uint32)> setR = {})
            : sn (s), busName (std::move (names)), onAddBus (std::move (add)), getRoute (std::move (getR)), setRoute (std::move (setR))
        {
            for (auto* l : { &head, &groupHead })
            {
                l->setFont (juce::FontOptions (10.5f, juce::Font::bold));
                l->setColour (juce::Label::textColourId, juce::Colour (0xffaab2bb));
                addAndMakeVisible (*l);
            }
            head.setText ("SEND LEVEL", juce::dontSendNotification);
            groupHead.setText ("ASSIGN", juce::dontSendNotification);
            groupHead.setJustificationType (juce::Justification::centred);
            groupHead.setTooltip ("GROUP sends the whole track, after its fader and pan, into that bus");
            groupHead.setVisible (setRoute != nullptr);
            toMix.setColour (juce::ToggleButton::textColourId, juce::Colour (0xffe8ebef));
            toMix.setTooltip ("Off: the track is heard only through the groups it is assigned to (assign at least one first)");
            toMix.onClick = [this]
            {
                if (! setRoute || ! getRoute) return;
                auto r = getRoute();
                r = toMix.getToggleState() ? (r & ~kOffMix) : (r | kOffMix);
                setRoute (r); refresh();
            };
            if (setRoute) addAndMakeVisible (toMix);
            for (int k = 0; k < mdaw::SendNode::kSends; ++k)
            {
                auto& r = rows[(size_t) k];
                r.name.setColour (juce::Label::textColourId, juce::Colour (0xffe8ebef));
                r.name.setFont (juce::FontOptions (12.0f));
                addAndMakeVisible (r.name);
                r.level.setSliderStyle (juce::Slider::LinearHorizontal);
                r.level.setTextBoxStyle (juce::Slider::TextBoxRight, false, 52, 18);
                r.level.setRange (-90.0, 6.0, 0.1);
                r.level.setSkewFactorFromMidPoint (-12.0);
                r.level.setDoubleClickReturnValue (true, 0.0);
                r.level.textFromValueFunction = [] (double v) { return v <= -89.5 ? juce::String ("Off") : juce::String (v, 1) + " dB"; };
                r.level.onValueChange = [this, k] { sn.levelDb[(size_t) k] = (float) rows[(size_t) k].level.getValue(); };
                addAndMakeVisible (r.level);
                r.pre.setTooltip ("Before the fader (off: after it)");
                r.pre.onClick = [this, k] { sn.pre[(size_t) k] = rows[(size_t) k].pre.getToggleState(); };
                addAndMakeVisible (r.pre);
                r.group.setClickingTogglesState (false);
                r.group.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffe9a33a));
                r.group.setColour (juce::TextButton::textColourOnId, juce::Colours::black);
                r.group.setTooltip ("Assign: the whole track, after its fader and pan, into this bus as a group");
                r.group.onClick = [this, k]
                {
                    if (! setRoute || ! getRoute) return;
                    setRoute (getRoute() ^ (1u << k)); refresh();
                };
                if (setRoute) addAndMakeVisible (r.group);
            }
            addBus.onClick = [this] { if (onAddBus) onAddBus(); refresh(); };
            addAndMakeVisible (addBus);
            refresh();
            setSize (setRoute ? 450 : 380, 8 + 18 + mdaw::SendNode::kSends * 28 + 34);
            startTimerHz (10);
        }
        void refresh()
        {
            bool missing = false;
            for (int k = 0; k < mdaw::SendNode::kSends; ++k)
            {
                auto& r = rows[(size_t) k];
                const auto n = busName ? busName (k) : juce::String();
                missing = missing || n.isEmpty();
                r.name.setText (juce::String (k + 1) + "  " + (n.isNotEmpty() ? n : juce::String ("(no bus yet)")), juce::dontSendNotification);
                r.name.setAlpha (n.isNotEmpty() ? 1.0f : 0.5f);
                r.level.setEnabled (n.isNotEmpty()); r.pre.setEnabled (n.isNotEmpty());
                if (! r.level.isMouseButtonDown()) r.level.setValue (sn.levelDb[(size_t) k].load(), juce::dontSendNotification);
                r.pre.setToggleState (sn.pre[(size_t) k].load(), juce::dontSendNotification);
                r.group.setEnabled (n.isNotEmpty());
                r.group.setToggleState (getRoute && ((getRoute() >> k) & 1u) != 0, juce::dontSendNotification);
            }
            if (getRoute)
            {
                const auto r = getRoute();
                toMix.setToggleState ((r & kOffMix) == 0 || (r & 0xffu) == 0, juce::dontSendNotification);
                toMix.setEnabled ((r & 0xffu) != 0);
            }
            addBus.setEnabled (missing && onAddBus != nullptr);
        }
        void timerCallback() override { refresh(); }
        void resized() override
        {
            auto r = getLocalBounds().reduced (6, 4);
            {
                auto bottom = r.removeFromBottom (24);
                addBus.setBounds (bottom.removeFromLeft (110));
                bottom.removeFromLeft (12);
                toMix.setBounds (bottom);
            }
            r.removeFromBottom (6);
            {
                auto top = r.removeFromTop (18);
                if (setRoute) groupHead.setBounds (top.removeFromRight (62).withTrimmedLeft (6));
                head.setBounds (top.withTrimmedLeft (116));
            }
            for (auto& row : rows)
            {
                auto line = r.removeFromTop (28).reduced (0, 3);
                row.name.setBounds (line.removeFromLeft (120));
                if (setRoute) { row.group.setBounds (line.removeFromRight (62).withTrimmedLeft (6)); }
                row.pre.setBounds (line.removeFromRight (52));
                row.level.setBounds (line);
            }
        }
    };
    void showSends()
    {
        if (sends == nullptr) return;
        auto p = std::make_unique<SendsPanel> (*sends, busName, onAddBus, getRoute, setRoute);
        juce::CallOutBox::launchAsynchronously (std::move (p), sendsB.getScreenBounds(), nullptr);
    }
    graphite::LeftOnly<juce::Slider> fader;
    juce::Rectangle<int> meterArea, grArea, vuArea;
    std::vector<std::pair<juce::Rectangle<int>, juce::String>> headers, knobText;
    std::vector<juce::Rectangle<float>> dials;   // the squares the knobs are drawn in, for their shadows and scales
    juce::StringArray knobLabels;
    float level = 0, compGr = 0, gateGr = 0, vuDb = -40.0f;
    std::unique_ptr<graphite::Switch> weightSw;   // Ridgeline's Weight, Cumberland's Push, Marlow's Drive
    std::unique_ptr<graphite::Switch> lineSw;     // Marlow's Mic/Line
    std::unique_ptr<graphite::StepRing> midRing, lowRing;   // Marlow's double knobs: the frequency rings
    std::unique_ptr<graphite::Knob> lustreSel, lustreAmt;   // Northgate only: the lustre box

    // Cumberland's trim: a thin brass line down each side of the strip, and one above and below every section's name
    void paintBrass (juce::Graphics& g, juce::Rectangle<float> b) const
    {
        const juce::Colour brass (0xffc79a4b), dark (0x90000000);
        for (float x : { b.getX() + 1.6f, b.getRight() - 2.6f })
        {
            g.setColour (dark);  g.fillRect (x + 0.8f, b.getY() + 3, 0.8f, b.getHeight() - 6);
            g.setColour (brass.withAlpha (0.75f)); g.fillRect (x, b.getY() + 3, 0.9f, b.getHeight() - 6);
        }
        // a sunrise in brass above and below the fader's knob
        if (fader.isRotary() && ! dials.empty())
        {
            const auto knob = dials.back();
            const auto area = fader.getBounds().toFloat().withTrimmedBottom (20.0f).reduced (3.0f, 6.0f);
            const auto c = knob.getCentre();
            juce::Graphics::ScopedSaveState keep (g);
            g.reduceClipRegion (area.toNearestInt());
            for (float up : { -1.0f, 1.0f })
            {
                const float reach = up < 0 ? c.y - area.getY() : area.getBottom() - c.y, start = knob.getWidth() * 0.5f + 9.0f;
                if (reach < start + 14.0f) continue;     // no room on a short strip
                for (int k = -4; k <= 4; ++k)
                {
                    const float a = (float) k * 0.105f, len = reach * (1.0f - 0.055f * (float) std::abs (k));
                    const juce::Point<float> d (std::sin (a), up * std::cos (a));
                    g.setColour (dark.withMultipliedAlpha (0.6f)); g.drawLine ({ c + d * start + juce::Point<float> (0.8f, 0.8f), c + d * len + juce::Point<float> (0.8f, 0.8f) }, k % 2 == 0 ? 1.4f : 0.7f);
                    g.setColour (brass.withAlpha (k % 2 == 0 ? 0.70f : 0.45f)); g.drawLine ({ c + d * start, c + d * len }, k % 2 == 0 ? 1.3f : 0.7f);
                }
            }
        }
        for (const auto& [r, label] : headers)
        {
            juce::ignoreUnused (label);
            const auto f = r.toFloat();
            g.setColour (brass.withAlpha (0.8f)); g.fillRect (f.getX(), f.getY() - 0.9f, f.getWidth(), 0.8f);
            g.setColour (brass.withAlpha (0.8f)); g.fillRect (f.getX(), f.getBottom() + 0.2f, f.getWidth(), 0.8f);
        }
    }

    // Evenlode's trim: three nickel speed lines down each edge, and one over and under every section's name
    void paintNickel (juce::Graphics& g, juce::Rectangle<float> b) const
    {
        const juce::Colour nickel (0xffd5dcd6), dark (0xa0000000);
        for (int k = 0; k < 3; ++k)
            for (bool right : { false, true })
            {
                const float in = 0.8f + (float) k * 1.3f, x = right ? b.getRight() - in - 0.6f : b.getX() + in, cut = 3.0f + (float) k * 5.0f;   // stepped ends
                g.setColour (nickel.withAlpha (0.75f - 0.2f * (float) k)); g.fillRect (x, b.getY() + cut, 0.6f, b.getHeight() - 2 * cut);
            }
        for (const auto& [r, label] : headers)
        {
            juce::ignoreUnused (label);
            const auto f = r.toFloat();
            for (float y : { f.getY() - 0.9f, f.getBottom() + 0.1f })
            {
                g.setColour (dark); g.fillRect (f.getX(), y + 0.6f, f.getWidth(), 0.6f);
                g.setColour (nickel.withAlpha (0.85f)); g.fillRect (f.getX(), y, f.getWidth(), 0.7f);
            }
        }
    }

    // Ridgeline's and Cumberland's meter bridge: a VU per channel (cream face, black needle, red over 0 VU = -18 dBFS)
    void paintVu (juce::Graphics& g) const
    {
        if (vuArea.isEmpty()) return;
        auto b = vuArea.toFloat();
        g.setColour (juce::Colour (0xff0d0e10)); g.fillRoundedRectangle (b, 2.5f);
        auto f = b.reduced (2.5f);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xfff3ead0), 0, f.getY(), juce::Colour (0xffdccfa8), 0, f.getBottom(), false));
        g.fillRoundedRectangle (f, 1.5f);
        const juce::Point<float> pv { f.getCentreX(), f.getBottom() + f.getHeight() * 0.55f };
        const float len = f.getHeight() * 1.35f;
        auto ang = [] (float vu) { return juce::jmap (juce::jlimit (-20.0f, 3.0f, vu), -20.0f, 3.0f, -0.78f, 0.78f); };
        juce::Graphics::ScopedSaveState keep (g);
        g.reduceClipRegion (f.toNearestInt());
        juce::Path arc, red;
        arc.addCentredArc (pv.x, pv.y, len * 0.86f, len * 0.86f, 0, ang (-20), ang (0), true);
        red.addCentredArc (pv.x, pv.y, len * 0.86f, len * 0.86f, 0, ang (0), ang (3), true);
        g.setColour (juce::Colour (0xff1e1a14)); g.strokePath (arc, juce::PathStrokeType (0.8f));
        g.setColour (juce::Colour (0xffc0392b)); g.strokePath (red, juce::PathStrokeType (2.0f));
        for (float v : { -20.0f, -10.0f, -7.0f, -5.0f, -3.0f, -1.0f, 0.0f, 1.0f, 2.0f, 3.0f })
        {
            const float a = ang (v);
            const juce::Point<float> d { std::sin (a), -std::cos (a) };
            g.setColour (v > 0 ? juce::Colour (0xffc0392b) : juce::Colour (0xff1e1a14));
            g.drawLine ({ pv + d * (len * 0.86f), pv + d * (len * 0.94f) }, 0.8f);
        }
        g.setColour (juce::Colour (0xff1e1a14));
        g.setFont (juce::FontOptions (6.5f, juce::Font::bold));
        g.drawText ("VU", f.withTrimmedTop (f.getHeight() * 0.55f), juce::Justification::centred);
        const float a = ang (vuDb);
        g.setColour (juce::Colour (0xff121010));
        g.drawLine ({ pv, pv + juce::Point<float> (std::sin (a), -std::cos (a)) * (len * 0.97f) }, 1.0f);
    }

    void updateHardLabel (juce::TextButton& b)
    {
        const bool on = b.getToggleState();
        if (model != mdaw::GraphiteStrip::evenlode95) { b.setButtonText (on ? "HARD" : "SOFT"); return; }
        b.setButtonText (on ? "EVEN" : "TAPER");
        if (switches.size() < 9) return;                // still being made
        // the outer bands' keys do one thing in each character, as on the desk it follows
        switches[7]->setButtonText (on ? "BEL" : "x3");
        switches[7]->setTooltip (on ? "HF bell (off: shelf)" : "HMF range times 3: 1.8 to 21 kHz");
        switches[8]->setButtonText (on ? "BEL" : juce::String (juce::CharPointer_UTF8 ("\xc3\xb7" "3")));
        switches[8]->setTooltip (on ? "LF bell (off: shelf)" : "LMF range divided by 3: 67 to 833 Hz");
    }
};

// The mix-bus compressor: threshold, stepped ratio / attack / release, makeup, and a gain-reduction needle.
class BusCompView final : public juce::Component, private juce::Timer
{
public:
    // a brushed black module: a big VU meter of gain reduction, turquoise knobs with their scales, and a white IN key
    explicit BusCompView (mdaw::GraphiteBusComp& c) : comp (c)
    {
        using namespace graphite;
        setLookAndFeel (&look());
        inSw = std::make_unique<Switch> ("IN", c.in, juce::Colour (0xfff4f3ee), "Bus compressor in");
        inSw->setColour (juce::TextButton::buttonColourId, juce::Colour (0xff4a4d52));
        inSw->setColour (juce::TextButton::textColourOffId, juce::Colour (0xffb8bcc2));
        addAndMakeVisible (*inSw);
        thresh = std::make_unique<Knob> (c.threshDb, grey, -20, 10, 0, "Threshold");
        thresh->textFn = db;
        makeup = std::make_unique<Knob> (c.makeupDb, grey, 0, 15, 0, "Makeup gain");
        makeup->textFn = db;
        mixK = std::make_unique<Knob> (c.mix, grey, 0, 1, 1, "Mix: the dry mix blended with the compressed one, for parallel compression (100% = all compressed)");
        mixK->textFn = [] (double v) { return juce::String (juce::roundToInt (v * 100)) + "%"; };
        for (auto* k : { thresh.get(), makeup.get(), mixK.get() }) { k->getProperties().set ("knob", 3); addAndMakeVisible (*k); }

        auto stepped = [this] (juce::Slider& s, std::atomic<int>& v, int count, std::function<juce::String (int)> label, const juce::String& tip)
        {
            s.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            s.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
            s.getProperties().set ("knob", 3);
            s.setRange (0, count - 1, 1);
            s.setValue (v.load(), juce::dontSendNotification);
            s.setTooltip (tip);
            s.setPopupDisplayEnabled (true, true, nullptr);
            s.textFromValueFunction = [label] (double x) { return label ((int) x); };
            s.onValueChange = [&s, &v] { v = (int) s.getValue(); };
            s.setMouseDragSensitivity (120);
            addAndMakeVisible (s);
        };
        stepped (ratio, c.ratio, 3, [] (int i) { return juce::String (mdaw::GraphiteBusComp::kRatios[i], 0) + ":1"; }, "Ratio");
        stepped (attack, c.attack, 6, [] (int i) { return juce::String (mdaw::GraphiteBusComp::kAttackMs[i], 1) + " ms"; }, "Attack");
        stepped (release, c.release, 5, [] (int i) {
            const float s = mdaw::GraphiteBusComp::kReleaseS[i];
            return s < 0 ? juce::String ("Auto") : juce::String (s, 1) + " s"; }, "Release");
        popB.onClick = [this] { if (onPopOut) onPopOut(); };
        addAndMakeVisible (popB);
        startTimerHz (30);
    }
    ~BusCompView() override { setLookAndFeel (nullptr); }

    // the pop-out key at the top right: the main output opens the compressor enlarged in a window of its own (the
    // two views work the same compressor, and each follows what the other one changes). Unset, the key is hidden.
    std::function<void()> onPopOut;
    void setPopOutTip (const juce::String& tip) { popB.setTooltip (tip); }
    void setPopOutShown (bool b) { popB.setVisible (b); }
    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (e.eventComponent == this && e.y < 20 && onPopOut) onPopOut();   // double-click the title too
    }

    // the height it looks best at for a width (the main output gives it this, or less on a short screen)
    static int idealHeight (int width) { return juce::jlimit (230, 330, juce::roundToInt ((float) width * 1.42f)); }

    // after an undo set the controls behind its back
    void refresh()
    {
        inSw->setToggleState (comp.in.load(), juce::dontSendNotification);
        thresh->setValue (comp.threshDb.load(), juce::dontSendNotification);
        makeup->setValue (comp.makeupDb.load(), juce::dontSendNotification);
        mixK->setValue (comp.mix.load(), juce::dontSendNotification);
        ratio.setValue (comp.ratio.load(), juce::dontSendNotification);
        attack.setValue (comp.attack.load(), juce::dontSendNotification);
        release.setValue (comp.release.load(), juce::dontSendNotification);
    }

    // drawn as shapes every time (no cached picture), so it stays sharp at any zoom and under the Loupe
    void paint (juce::Graphics& g) override
    {
        drawPlate (g);
        drawNeedle (g);
    }

    void resized() override
    {
        cells.clear();
        const int ps = juce::jlimit (14, 24, getWidth() / 14);
        popB.setBounds (getWidth() - ps - 14, 2, ps, ps);
        auto r = getLocalBounds().reduced (8, 6);
        r.removeFromTop (16);                                   // title
        r.removeFromBottom (12);                                // the name along the bottom
        const int meterH = juce::jlimit (52, 96, r.getHeight() * 30 / 100);
        meterBox = r.removeFromTop (meterH);
        r.removeFromTop (4);
        const int rowH = r.getHeight() / 3;
        auto cell = [&] (juce::Rectangle<int> c, juce::Slider& k, const juce::String& name, juce::StringArray scale, bool stepped)
        {
            const int labelH = 10;
            auto inner = c.withTrimmedTop (labelH);
            // room around the knob for its dots and the values at the ends of its travel (low left and right)
            const int kd = juce::jlimit (18, 46, std::min (inner.getWidth() - 40, inner.getHeight() - 28));
            const auto kb = juce::Rectangle<int> (kd, kd).withCentre ({ inner.getCentreX(), inner.getY() + kd / 2 + 9 });
            k.setBounds (kb);
            cells.push_back ({ c.removeFromTop (labelH), kb, name, scale, stepped });
        };
        auto row = [&] { auto x = r.removeFromTop (rowH); return x; };
        auto r1 = row(); auto r2 = row(); auto r3 = r;
        cell (r1.removeFromLeft (r1.getWidth() / 2), *thresh, "THRESHOLD", { "-20", "-5", "+10" }, false);
        cell (r1, *makeup, "MAKE UP", { "0", "", "+15" }, false);
        cell (r2.removeFromLeft (r2.getWidth() / 2), attack, "ATTACK", { ".1", ".3", "1", "3", "10", "30" }, true);
        cell (r2, release, "RELEASE", { ".1", ".3", ".6", "1.2", "AUTO" }, true);
        const int third = r3.getWidth() / 3;
        cell (r3.removeFromLeft (third), ratio, "RATIO", { "2", "4", "10" }, true);
        cell (r3.removeFromLeft (third), *mixK, "MIX", { "DRY", "", "WET" }, false);
        inSw->setBounds (r3.withSizeKeepingCentre (std::min (40, r3.getWidth() - 8), 20).translated (0, 4));
    }

private:
    struct Cell { juce::Rectangle<int> label, knob; juce::String name; juce::StringArray scale; bool stepped; };
    // two corner arrows pointing out: drawn as shapes, sharp at any size
    struct PopKey final : juce::Button
    {
        PopKey() : juce::Button ("Pop out") { setTooltip ("Open the bus compressor enlarged, in a window of its own"); }
        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            const auto b = getLocalBounds().toFloat().reduced (1.5f);
            g.setColour (juce::Colour (down ? 0xff3a3d42 : over ? 0xff2e3135 : 0xff232528));
            g.fillRoundedRectangle (b, 2.5f);
            g.setColour (juce::Colour (0x66c8ccd2)); g.drawRoundedRectangle (b, 2.5f, 0.8f);
            const auto in = b.reduced (b.getWidth() * 0.24f);
            const float a = in.getWidth() * 0.42f, t = std::max (1.1f, b.getWidth() / 12.0f);
            g.setColour (juce::Colour (over ? 0xfff4f3ee : 0xffb8bcc2));
            juce::Path p;
            p.startNewSubPath (in.getX(), in.getY() + a); p.lineTo (in.getX(), in.getY()); p.lineTo (in.getX() + a, in.getY());
            p.startNewSubPath (in.getRight() - a, in.getBottom()); p.lineTo (in.getRight(), in.getBottom()); p.lineTo (in.getRight(), in.getBottom() - a);
            p.startNewSubPath (in.getX(), in.getY()); p.lineTo (in.getX() + in.getWidth() * 0.4f, in.getY() + in.getHeight() * 0.4f);
            p.startNewSubPath (in.getRight(), in.getBottom()); p.lineTo (in.getRight() - in.getWidth() * 0.4f, in.getBottom() - in.getHeight() * 0.4f);
            g.strokePath (p, juce::PathStrokeType (t, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
    } popB;
    int ticks = 0;
    // the controls follow the compressor when the other view (or an undo) changed it; never one under the mouse
    void syncControls()
    {
        auto follow = [] (juce::Slider& s, double v) { if (! s.isMouseButtonDown() && std::abs (s.getValue() - v) > 1.0e-4) s.setValue (v, juce::dontSendNotification); };
        follow (*thresh, comp.threshDb.load()); follow (*makeup, comp.makeupDb.load()); follow (*mixK, comp.mix.load());
        follow (ratio, comp.ratio.load()); follow (attack, comp.attack.load()); follow (release, comp.release.load());
        if (inSw->getToggleState() != comp.in.load()) inSw->setToggleState (comp.in.load(), juce::dontSendNotification);
    }
    mdaw::GraphiteBusComp& comp;
    std::unique_ptr<graphite::Switch> inSw;
    std::unique_ptr<graphite::Knob> thresh, makeup, mixK;
    juce::Slider ratio, attack, release;
    juce::Rectangle<int> meterBox;
    std::vector<Cell> cells;
    float gr = 0;

    juce::Rectangle<float> face() const { return meterBox.toFloat().reduced (5, 5).withTrimmedBottom ((float) meterBox.getHeight() * 0.18f); }
    juce::Point<float> pivot() const { const auto f = face(); return { f.getCentreX(), f.getBottom() + f.getHeight() * 0.55f }; }
    float needleLength() const { return face().getHeight() * 1.32f; }
    static float angleFor (float db) { return juce::jmap (juce::jlimit (0.0f, 20.0f, db), 0.0f, 20.0f, -0.72f, 0.72f); }

    void drawPlate (juce::Graphics& g)
    {
        const auto b = getLocalBounds().toFloat();
        // brushed black panel
        g.setColour (juce::Colour (0xff1b1c1f)); g.fillRoundedRectangle (b.reduced (0.5f), 4.0f);
        juce::Random rnd (51);
        for (float yy = 1.5f; yy < b.getBottom() - 1; yy += 1.5f)   // the brushing: fine lines, as shapes
        {
            g.setColour (juce::Colours::white.withAlpha (0.012f + rnd.nextFloat() * 0.03f));
            const float x0 = rnd.nextFloat() * b.getWidth() * 0.3f, x1 = b.getWidth() - rnd.nextFloat() * b.getWidth() * 0.3f;
            g.fillRect (x0, yy, x1 - x0, 0.6f);
        }
        g.setGradientFill (juce::ColourGradient (juce::Colour (0x18ffffff), 0, 0, juce::Colours::transparentBlack, 0, b.getHeight() * 0.5f, false));
        g.fillRoundedRectangle (b.reduced (0.5f), 4.0f);
        g.setColour (juce::Colour (0xff0a0a0b)); g.drawRoundedRectangle (b.reduced (0.5f), 4.0f, 1.0f);
        // the fine border line inset into the panel, and the four screws
        g.setColour (juce::Colour (0x55c8ccd2)); g.drawRoundedRectangle (b.reduced (4.0f).withTrimmedTop (12), 3.0f, 0.8f);
        for (auto p : { juce::Point<float> (7, 7), { b.getRight() - 7, 7 }, { 7, b.getBottom() - 7 }, { b.getRight() - 7, b.getBottom() - 7 } })
        {
            g.setColour (juce::Colour (0xff050506)); g.fillEllipse (p.x - 3, p.y - 3, 6, 6);
            g.setColour (juce::Colour (0xff6a6e74)); g.drawEllipse (p.x - 3, p.y - 3, 6, 6, 0.8f);
        }
        g.setColour (juce::Colour (0xffe8e6e0));
        g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
        g.drawText ("BUS COMP", juce::Rectangle<float> (0, 3, b.getWidth(), 14), juce::Justification::centred);
        g.setFont (juce::FontOptions (7.5f, juce::Font::bold));
        g.setColour (juce::Colour (0xffb8bcc2));
        g.drawText ("STEREO BUS COMPRESSOR", juce::Rectangle<float> (0, b.getBottom() - 16, b.getWidth(), 10), juce::Justification::centred);

        // the VU meter: a black box, a cream face with the scale, and glass
        auto box = meterBox.toFloat();
        g.setColour (juce::Colour (0xff070708)); g.fillRoundedRectangle (box, 3.0f);
        g.setColour (juce::Colour (0xff3a3d42)); g.drawRoundedRectangle (box, 3.0f, 1.0f);
        const auto f = face();
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xfff3ead0), f.getCentreX(), f.getY(), juce::Colour (0xffd9cba3), f.getCentreX(), f.getBottom(), false));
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
            for (int db = 0; db <= 20; db += 2)
            {
                const float a = angleFor ((float) db);
                const bool major = db % 4 == 0;
                const auto dir = juce::Point<float> (std::sin (a), -std::cos (a));
                g.drawLine ({ pv + dir * (len * 0.86f), pv + dir * (len * (major ? 0.93f : 0.9f)) }, major ? 1.2f : 0.8f);
                if (major)
                {
                    const auto at = pv + dir * (len * 1.0f);
                    g.drawText (juce::String (db), juce::Rectangle<float> (20, 10).withCentre (at), juce::Justification::centred);
                }
            }
            g.setFont (juce::FontOptions (juce::jlimit (6.0f, 8.0f, f.getHeight() * 0.13f)));
            g.drawText ("dB  COMPRESSION", juce::Rectangle<float> (f.getX(), pv.y - len * 0.62f, f.getWidth(), 10), juce::Justification::centred);
        }
        // the lower part of the box with its zero screw
        const auto lower = box.withTop (f.getBottom() + 1).reduced (5, 1);
        g.setColour (juce::Colour (0xff141517)); g.fillRect (lower);
        const auto sc = juce::Point<float> (lower.getCentreX(), lower.getCentreY());
        g.setColour (juce::Colour (0xff2c2e32)); g.fillEllipse (sc.x - 4, sc.y - 4, 8, 8);
        g.setColour (juce::Colour (0xff0a0a0b)); g.drawLine (sc.x - 2.5f, sc.y + 2.5f, sc.x + 2.5f, sc.y - 2.5f, 1.2f);

        // knob names and scales: white dots at each step (or along the travel) and the values at the ends
        for (auto& c : cells)
        {
            g.setColour (juce::Colour (0xffeceae4));
            g.setFont (juce::FontOptions (8.5f, juce::Font::bold));
            g.drawText (c.name, c.label, juce::Justification::centred);
            const auto kc = c.knob.toFloat().getCentre();
            const float rad = (float) c.knob.getWidth() * 0.5f;
            const float a0 = juce::MathConstants<float>::pi * -0.8f, a1 = juce::MathConstants<float>::pi * 0.8f;   // the sliders' rotary range (JUCE default)
            const int dots = c.stepped ? c.scale.size() : 11;
            g.setFont (juce::FontOptions (7.5f, juce::Font::bold));
            for (int k = 0; k < dots; ++k)
            {
                const float t = dots > 1 ? (float) k / (float) (dots - 1) : 0.0f;
                const float a = a0 + t * (a1 - a0);
                const auto dir = juce::Point<float> (std::sin (a), -std::cos (a));
                const auto dot = kc + dir * (rad + 4.0f);
                g.setColour (juce::Colour (0xffeceae4)); g.fillEllipse (dot.x - 1.2f, dot.y - 1.2f, 2.4f, 2.4f);
                juce::String text;
                if (c.stepped) text = c.scale[k];
                else if (k == 0) text = c.scale[0];
                else if (k == dots / 2) text = c.scale[1];
                else if (k == dots - 1) text = c.scale[2];
                if (text.isNotEmpty())
                {
                    const auto at = kc + dir * (rad + 12.0f);
                    g.setColour (juce::Colour (0xffc9ccd1));
                    g.drawText (text, juce::Rectangle<float> (24, 9).withCentre (at), juce::Justification::centred);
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
        // glass: a soft highlight over the face
        g.setGradientFill (juce::ColourGradient (juce::Colour (0x38ffffff), f.getX(), f.getY(), juce::Colours::transparentWhite, f.getX(), f.getCentreY(), false));
        g.fillRoundedRectangle (f.withHeight (f.getHeight() * 0.5f), 2.0f);
    }

    void timerCallback() override
    {
        const float now = comp.grDb.load();
        const float before = gr;
        gr = now > gr ? gr + (now - gr) * 0.6f : gr + (now - gr) * 0.18f;   // a VU's ballistics: quick up, slower back
        if (std::abs (gr - before) > 0.005f) repaint (meterBox);
        if (++ticks % 8 == 0) syncControls();
    }
};
