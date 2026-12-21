#pragma once

// Graphite E panels: the channel strip and the mix-bus compressor. Dark grey panel, knob caps coloured by section.
#include <juce_gui_basics/juce_gui_basics.h>
#include "engine/GraphiteE.h"
#include "engine/ConsoleModules.h"
#include "TapeDeck.h"
#include "InsertRack.h"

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
            // skirt
            g.setColour (juce::Colour (0xff0e0f10)); g.fillEllipse (cx - rad, cy - rad, d, d);
            // cap
            const float cr = rad * 0.78f;
            g.setGradientFill (juce::ColourGradient (cap.brighter (0.25f), cx, cy - cr, cap.darker (0.45f), cx, cy + cr, false));
            g.fillEllipse (cx - cr, cy - cr, cr * 2, cr * 2);
            // pointer
            const float a = a0 + pos * (a1 - a0);
            juce::Path p; p.addRoundedRectangle (-1.1f, -rad, 2.2f, rad * 0.62f, 1.0f);
            g.setColour (juce::Colours::white.withAlpha (0.92f));
            g.fillPath (p, juce::AffineTransform::rotation (a).translated (cx, cy));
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
        std::function<juce::String (double)> textFn;
        std::atomic<float>& value;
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
        std::atomic<bool>& value;
        std::function<void()> onChange;
    };

    inline juce::String hz (double v) { return v >= 1000 ? juce::String (v / 1000.0, v >= 10000 ? 1 : 2) + " kHz" : juce::String ((int) std::round (v)) + " Hz"; }
    inline juce::String db (double v) { return (v > 0 ? "+" : "") + juce::String (v, 1) + " dB"; }
}

// One Graphite E channel strip: input, filters, dynamics, EQ, inserts, tape arm, mute, pan, fader.
class StripView final : public juce::Component
{
public:
    static constexpr int kWidth = 80, kIdealHeight = 860, kMinRow = 24, kMinFader = 120;
    // the shortest a channel strip (with sends) can be before its fader gets squeezed; the console scrolls below this
    static constexpr int kMinHeight = 18 + 6 * 13 + 7 * 18 + 2 * 18 + 8 + kMinFader + 15 * kMinRow;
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

    void setTitleTooltip (const juce::String& t) { title.setTooltip (t); }
    void setTitleColour (juce::Colour c) { title.setColour (juce::Label::textColourId, c); }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.eventComponent == &title && onTrackMenu) onTrackMenu (title);
    }
    std::function<void()> onLatencyChange;

    // tp and sn are null on an aux bus strip (no tape track, no sends)
    StripView (const juce::String& name, mdaw::GraphiteStrip& s, InsertRack& ir, mdaw::PlainChannel& ch, TapeTrack* tp, mdaw::SendNode* sn)
        : strip (s), rack (ir), channel (ch), tape (tp), sends (sn)
    {
        using namespace graphite;
        setLookAndFeel (&look());

        title.setText (name, juce::dontSendNotification);
        title.setJustificationType (juce::Justification::centred);
        title.setFont (juce::FontOptions (13.0f, juce::Font::bold));
        title.setColour (juce::Label::textColourId, text);
        title.addMouseListener (this, false);
        addAndMakeVisible (title);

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
        knob (s.inputDb, red, -20, 20, 0, "Input gain", db);
        sw (juce::CharPointer_UTF8 ("\xc3\x98"), s.phase, yellow, "Phase invert");
        knob (s.hpfHz, white, 0, 350, 0, "High-pass filter, 18 dB/oct (fully left = out)", [offOr] (double v) { return offOr (v, 15.9); }, 80);
        knob (s.lpfHz, white, 2900, 22000, 22000, "Low-pass filter, 12 dB/oct (fully right = out)",
              [] (double v) { return v >= 21999 ? juce::String ("Out") : graphite::hz (v); }, 9000);
        // the filters switch out at the ends of their travel
        knobs[1]->onValueChange = [this] { strip.hpfHz = knobs[1]->getValue() < 16.0 ? 0.0f : (float) knobs[1]->getValue(); };
        knobs[2]->onValueChange = [this] { strip.lpfHz = knobs[2]->getValue() >= 21999 ? 0.0f : (float) knobs[2]->getValue(); };
        knobs[2]->setValue (s.lpfHz.load() <= 0 ? 22000.0 : s.lpfHz.load(), juce::dontSendNotification);

        // dynamics
        sw ("DYN", s.dynIn, yellow, "Dynamics in");
        sw ("FST", s.compFast, yellow, "Compressor fast attack");
        sw ("PRE", s.dynPreEq, yellow, "Dynamics before the EQ (off: after)");
        knob (s.compRatio, grey, 1, 20, 1, "Compressor ratio (fully left = off, fully right = limit)",
              [] (double v) { return v < 1.05 ? juce::String ("Off") : v > 19.5 ? juce::String ("Limit") : juce::String (v, 1) + ":1"; }, 4);
        knob (s.compThreshDb, grey, -30, 10, 0, "Compressor threshold", db);
        knob (s.compReleaseS, grey, 0.1, 4, 0.3, "Compressor release", [] (double v) { return juce::String (v, 2) + " s"; }, 0.6);
        knob (s.gateThreshDb, green, -80, 0, -80, "Gate / expander threshold (fully left = off)",
              [] (double v) { return v < -79.5 ? juce::String ("Off") : graphite::db (v); });
        knob (s.gateRangeDb, green, 0, 40, 20, "Gate range", [] (double v) { return juce::String (v, 0) + " dB"; });
        knob (s.gateReleaseS, green, 0.05, 4, 0.2, "Gate release", [] (double v) { return juce::String (v, 2) + " s"; }, 0.4);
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
        knob (s.hfDb, red, -16, 16, 0, "HF gain", db);
        knob (s.hfHz, red, 1500, 16000, 10000, "HF frequency", hz, 6000);
        knob (s.hmfDb, green, -16, 16, 0, "HMF gain", db);
        knob (s.hmfHz, green, 600, 7000, 3000, "HMF frequency", hz, 2500);
        knob (s.hmfQ, green, 0.5, 2.5, 1, "HMF Q", [] (double v) { return "Q " + juce::String (v, 2); });
        knob (s.lmfDb, blue, -16, 16, 0, "LMF gain", db);
        knob (s.lmfHz, blue, 200, 2500, 600, "LMF frequency", hz, 800);
        knob (s.lmfQ, blue, 0.5, 2.5, 1, "LMF Q", [] (double v) { return "Q " + juce::String (v, 2); });
        knob (s.lfDb, brown, -16, 16, 0, "LF gain", db);
        knob (s.lfHz, brown, 30, 450, 100, "LF frequency", hz, 120);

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
            for (int k = 0; k < mdaw::SendNode::kSends; ++k)
                knob (sn->levelDb[(size_t) k], yellow, -90, 6, -90, "Aux " + juce::String (k + 1) + " send (fully left = off)",
                      [] (double v) { return v <= -89.5 ? juce::String ("Off") : graphite::db (v); }, -12);
        if (sn != nullptr)
            for (int k = 0; k < mdaw::SendNode::kSends; ++k)
                sw (juce::String (k + 1), sn->pre[(size_t) k], yellow, "Aux " + juce::String (k + 1) + " send before the fader (off: after)");

        // tape, mute, pan, fader
        arm.setClickingTogglesState (true);
        armFlag = tp != nullptr ? &tp->armed : nullptr;
        arm.setToggleState (tp != nullptr && tp->armed.load(), juce::dontSendNotification);
        arm.setColour (juce::TextButton::buttonOnColourId, red);
        arm.setTooltip ("Record-arm this track");
        arm.onClick = [this] { if (armFlag != nullptr) *armFlag = arm.getToggleState(); };
        if (tp != nullptr) addAndMakeVisible (arm);
        mute.setClickingTogglesState (true);
        mute.setToggleState (ch.mute.load(), juce::dontSendNotification);
        mute.setColour (juce::TextButton::buttonOnColourId, red);
        mute.setTooltip ("Mute");
        mute.onClick = [this] { channel.mute = mute.getToggleState(); };
        addAndMakeVisible (mute);
        solo.setClickingTogglesState (true);
        solo.setToggleState (ch.solo.load(), juce::dontSendNotification);
        solo.setColour (juce::TextButton::buttonOnColourId, yellow);
        solo.setColour (juce::TextButton::textColourOnId, juce::Colours::black);
        solo.setTooltip (juce::String (juce::CharPointer_UTF8 ("Solo: hear only the soloed tracks (aux buses keep playing, so their reverb stays). Phase invert is the \xc3\x98 button at the top.")));
        solo.onClick = [this] { channel.setSolo (solo.getToggleState()); };
        addAndMakeVisible (solo);

        knob (ch.pan, blue, -1, 1, 0, "Pan", [] (double v) {
            return std::abs (v) < 0.005 ? juce::String ("C") : (v < 0 ? "L" : "R") + juce::String ((int) std::round (std::abs (v) * 100)); });
        panKnob = knobs.back().get();

        knobLabels = { "IN", "HPF", "LPF", "RATIO", "THRESH", "REL", "GATE", "RANGE", "G REL",
                       "HF", "FREQ", "HMF", "FREQ", "Q", "LMF", "FREQ", "Q", "LF", "FREQ" };
        if (sn != nullptr) knobLabels.addArray (juce::StringArray { "AUX 1", "AUX 2", "AUX 3", "AUX 4" });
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
    }

    ~StripView() override { setLookAndFeel (nullptr); }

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

    void tick()
    {
        level = std::max (channel.meter.load(), level * 0.85f);
        compGr = std::max (strip.compGrDb.load(), compGr * 0.8f);
        gateGr = std::max (strip.gateGrDb.load(), gateGr * 0.8f);
        repaint (meterArea); repaint (grArea);
    }

    void paint (juce::Graphics& g) override
    {
        using namespace graphite;
        auto b = getLocalBounds().toFloat().reduced (1);
        g.setColour (panel); g.fillRoundedRectangle (b, 3);
        g.setColour (panelEdge); g.drawRoundedRectangle (b, 3, 1);

        g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
        for (auto& [r, label] : headers)
        {
            g.setColour (juce::Colour (0xff1f2124)); g.fillRect (r);
            g.setColour (dim); g.drawText (label, r, juce::Justification::centred);
        }
        for (auto& [r, label] : rowLabels) { g.setColour (dim); g.drawText (label, r, juce::Justification::centred); }
        g.setFont (juce::FontOptions (9.5f, juce::Font::bold));
        g.setColour (dim);
        for (int i = 0; i < (int) knobs.size() && i < knobLabels.size(); ++i)
        {
            auto kb = knobs[(size_t) i]->getBounds();
            g.drawText (knobLabels[i], kb.getX() - 8, kb.getBottom(), kb.getWidth() + 16, 10, juce::Justification::centred);
        }

        // gain reduction: comp (yellow) and gate (green), 0 to 20 dB down
        g.setColour (juce::Colour (0xff101113)); g.fillRect (grArea);
        auto gr = grArea.toFloat().reduced (1);
        auto top = gr.removeFromTop (gr.getHeight() * 0.5f);
        g.setColour (yellow); g.fillRect (top.withWidth (top.getWidth() * juce::jlimit (0.0f, 1.0f, compGr / 20.0f)));
        g.setColour (green);  g.fillRect (gr.withWidth (gr.getWidth() * juce::jlimit (0.0f, 1.0f, gateGr / 20.0f)));

        g.setColour (juce::Colour (0xff101113)); g.fillRect (meterArea);
        const float d = level > 0 ? 20.0f * std::log10 (level) : -90.0f;
        const float k = juce::jlimit (0.0f, 1.0f, (d + 60.0f) / 66.0f);
        auto m = meterArea.toFloat(); auto lit = m.removeFromBottom (m.getHeight() * k);
        g.setColour (d > -0.1f ? red : d > -12.0f ? yellow : green);
        g.fillRect (lit);
    }

    // bus strips (no sends) use the channel row height too, so their knobs line up and their fader is longer
    static constexpr int knobRows() { return 15; }
    static constexpr int fixedHeight() { return kMinHeight - knobRows() * kMinRow; }

    void resized() override
    {
        headers.clear(); rowLabels.clear();
        auto r = getLocalBounds().reduced (4, 3);
        title.setBounds (r.removeFromTop (18));

        // knob rows shrink on short screens, and the fader always keeps at least kMinFader
        const int row = std::clamp ((getHeight() - fixedHeight()) / knobRows(), kMinRow, 40);
        const int lab = 10;                                                // room for the label under each knob
        int ki = 0, si = 0;
        auto header = [&] (const juce::String& s) { headers.push_back ({ r.removeFromTop (12), s }); r.removeFromTop (1); };
        auto knobRow = [&] (int count, const juce::String& label = {})
        {
            auto line = r.removeFromTop (row);
            if (label.isNotEmpty()) rowLabels.push_back ({ line.removeFromLeft (14).toNearestInt(), label });
            const int w = line.getWidth() / 2;
            for (int c = 0; c < count; ++c) knobs[(size_t) ki++]->setBounds (line.removeFromLeft (w).withTrimmedBottom (lab).reduced (1));
            return line;
        };
        auto switchRow = [&] (int count)
        {
            auto line = r.removeFromTop (16);
            const int w = line.getWidth() / count;
            for (int c = 0; c < count; ++c) switches[(size_t) si++]->setBounds (line.removeFromLeft (w).reduced (1, 0));
            r.removeFromTop (2);
        };

        // input: gain knob + phase switch
        {
            auto line = r.removeFromTop (row);
            knobs[(size_t) ki++]->setBounds (line.removeFromLeft (line.getWidth() / 2).withTrimmedBottom (lab).reduced (1));
            switches[(size_t) si++]->setBounds (line.withTrimmedBottom (lab).withSizeKeepingCentre (26, 16));
        }
        header ("FILTERS");
        knobRow (2);
        header ("DYNAMICS");
        switchRow (3);
        knobRow (2);                                   // ratio, threshold
        {
            auto rest = knobRow (1);                   // release ...
            (void) rest;
            auto line = juce::Rectangle<int> (knobs[(size_t) ki - 1]->getRight() + 4, knobs[(size_t) ki - 1]->getBounds().getCentreY() - 6, 30, 12);
            grArea = line;                             // ... and the gain-reduction meter beside it
        }
        knobRow (2);                                   // gate threshold, range
        {
            auto line = r.removeFromTop (row);
            knobs[(size_t) ki++]->setBounds (line.removeFromLeft (line.getWidth() / 2).withTrimmedBottom (lab).reduced (1));
            switches[(size_t) si++]->setBounds (line.withTrimmedBottom (lab).withSizeKeepingCentre (30, 16));
        }
        header ("EQ");
        switchRow (2);                                 // EQ in, voicing
        switchRow (2);                                 // HF bell, LF bell
        knobRow (2);                                   // HF
        knobRow (2);                                   // HMF
        knobRow (1);                                   // HMF Q
        knobRow (2);                                   // LMF
        knobRow (1);                                   // LMF Q
        knobRow (2);                                   // LF

        header ("INSERTS");
        for (auto& b : slotButtons) { b.setBounds (r.removeFromTop (16).reduced (1, 0)); r.removeFromTop (2); }
        if (sends != nullptr)
        {
            header ("SENDS");
            knobRow (2);
            knobRow (2);
            switchRow (4);
        }
        {
            // R  S  M on one line, the pan knob under them
            auto buttons = r.removeFromTop (20).reduced (1, 1);
            const int bw = buttons.getWidth() / 3;
            arm.setBounds (buttons.removeFromLeft (bw).reduced (1, 0));
            mute.setBounds (buttons.removeFromRight (bw).reduced (1, 0));
            solo.setBounds (buttons.reduced (1, 0));
            auto line = r.removeFromTop (row).reduced (1, 0);
            panKnob->setBounds (line.withTrimmedBottom (lab).withSizeKeepingCentre (row - lab, row - lab));
        }
        r.removeFromTop (2);
        meterArea = r.removeFromRight (6).withTrimmedBottom (20);
        fader.setBounds (r);
    }

private:
    mdaw::GraphiteStrip& strip;
    InsertRack& rack;
    mdaw::PlainChannel& channel;
    TapeTrack* tape;
    std::atomic<bool>* armFlag = nullptr;
    mdaw::SendNode* sends;
    std::atomic<bool> dummy { false };
    juce::Label title;
    std::vector<std::unique_ptr<graphite::Knob>> knobs;
    std::vector<std::unique_ptr<graphite::Switch>> switches;
    graphite::Knob* panKnob = nullptr;
    std::array<juce::TextButton, InsertRack::kSlots> slotButtons;
    juce::TextButton arm { "R" }, mute { "M" }, solo { "S" };
    juce::Slider fader;
    juce::Rectangle<int> meterArea, grArea;
    std::vector<std::pair<juce::Rectangle<int>, juce::String>> headers, rowLabels;
    juce::StringArray knobLabels;
    float level = 0, compGr = 0, gateGr = 0;

    static void updateHardLabel (juce::TextButton& b) { b.setButtonText (b.getToggleState() ? "HARD" : "SOFT"); }
};

// The mix-bus compressor: threshold, stepped ratio / attack / release, makeup, and a gain-reduction needle.
class BusCompView final : public juce::Component, private juce::Timer
{
public:
    explicit BusCompView (mdaw::GraphiteBusComp& c) : comp (c)
    {
        using namespace graphite;
        setLookAndFeel (&look());
        inSw = std::make_unique<Switch> ("IN", c.in, yellow, "Bus compressor in");
        addAndMakeVisible (*inSw);
        thresh = std::make_unique<Knob> (c.threshDb, grey, -20, 10, 0, "Threshold");
        thresh->textFn = db;
        makeup = std::make_unique<Knob> (c.makeupDb, grey, 0, 15, 0, "Makeup gain");
        makeup->textFn = db;
        for (auto* k : { thresh.get(), makeup.get() }) addAndMakeVisible (*k);

        auto stepped = [this] (juce::Slider& s, std::atomic<int>& v, int count, std::function<juce::String (int)> label, const juce::String& tip)
        {
            s.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            s.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
            s.setColour (juce::Slider::rotarySliderFillColourId, graphite::black);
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
        startTimerHz (30);
    }
    ~BusCompView() override { setLookAndFeel (nullptr); }

    // after an undo set the controls behind its back
    void refresh()
    {
        inSw->setToggleState (comp.in.load(), juce::dontSendNotification);
        thresh->setValue (comp.threshDb.load(), juce::dontSendNotification);
        makeup->setValue (comp.makeupDb.load(), juce::dontSendNotification);
        ratio.setValue (comp.ratio.load(), juce::dontSendNotification);
        attack.setValue (comp.attack.load(), juce::dontSendNotification);
        release.setValue (comp.release.load(), juce::dontSendNotification);
    }

    void paint (juce::Graphics& g) override
    {
        using namespace graphite;
        g.setColour (panel); g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (1), 3);
        g.setColour (dim); g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
        g.drawText ("BUS COMP", getLocalBounds().removeFromTop (14), juce::Justification::centred);
        for (auto& [r, s] : labels) g.drawText (s, r, juce::Justification::centred);

        // needle meter, 0 to 20 dB of gain reduction
        auto m = meter.toFloat();
        g.setColour (juce::Colour (0xffe9dfc4)); g.fillRoundedRectangle (m, 2);
        g.setColour (juce::Colour (0xff3a3226));
        const auto pivot = juce::Point<float> (m.getCentreX(), m.getBottom() + m.getHeight() * 0.6f);
        const float a = juce::jmap (juce::jlimit (0.0f, 20.0f, gr), 0.0f, 20.0f, 0.75f, -0.75f);
        const auto tip = pivot + juce::Point<float> (std::sin (a), -std::cos (a)) * (m.getHeight() * 1.45f);
        g.drawLine ({ pivot, tip }, 1.4f);
        g.setFont (juce::FontOptions (8.0f));
        g.drawText ("GR", m.removeFromBottom (10), juce::Justification::centred);
    }

    void resized() override
    {
        labels.clear();
        auto r = getLocalBounds().reduced (4);
        r.removeFromTop (14);
        meter = r.removeFromTop (34).reduced (4, 0);
        r.removeFromTop (4);
        inSw->setBounds (r.removeFromTop (16).withSizeKeepingCentre (40, 16));
        r.removeFromTop (2);
        auto pairRow = [&] (juce::Component& a, const juce::String& la, juce::Component& b, const juce::String& lb)
        {
            auto line = r.removeFromTop (34);
            auto left = line.removeFromLeft (line.getWidth() / 2);
            a.setBounds (left.removeFromTop (26).reduced (1)); labels.push_back ({ left, la });
            b.setBounds (line.removeFromTop (26).reduced (1)); labels.push_back ({ line, lb });
        };
        pairRow (*thresh, "THR", ratio, "RATIO");
        pairRow (attack, "ATK", release, "REL");
        auto line = r.removeFromTop (34);
        makeup->setBounds (line.removeFromTop (26).withSizeKeepingCentre (26, 26));
        labels.push_back ({ line, "MAKEUP" });
    }

private:
    mdaw::GraphiteBusComp& comp;
    std::unique_ptr<graphite::Switch> inSw;
    std::unique_ptr<graphite::Knob> thresh, makeup;
    juce::Slider ratio, attack, release;
    juce::Rectangle<int> meter;
    std::vector<std::pair<juce::Rectangle<int>, juce::String>> labels;
    float gr = 0;

    void timerCallback() override
    {
        const float now = comp.grDb.load();
        gr = now > gr ? now : gr + (now - gr) * 0.25f;
        repaint (meter.expanded (2));
    }
};
