#pragma once

// UltimateFX's faceplate: a rack face with the machine list, the program keys, a green display that names the machine,
// the program and the control you last moved, the knobs that machine has, and IN / OUT meters. Shared by the VST3
// plugin, The Workshop and the Modular DAW.
#include <juce_gui_basics/juce_gui_basics.h>
#include "dsp/UltimateEngine.h"

namespace ufx
{
// the knobs, in the order they sit on the face
inline const std::array<int, 20>& knobIds()
{
    static const std::array<int, 20> k { pPredelay, pDecay, pSize, pDiffusion, pTimeL, pTimeR, pFeedback, pPitchA, pPitchB, pFine,
                                         pLoContour, pProcess, pHiCut, pLowCut, pModRate, pModDepth, pCharacter, pWidth, pMix, pOutput };
    return k;
}

struct UltimateControls
{
    virtual ~UltimateControls() = default;
    virtual float get (int id) = 0;
    virtual void set (int id, float v) = 0;
    virtual void begin (int) {}
    virtual void end (int) {}
    virtual void pickStyle (int s) = 0;   // a new machine with its own starting settings
};

// straight onto the engine
struct DirectControls final : UltimateControls
{
    explicit DirectControls (Processor& e) : p (e) {}
    float get (int id) override { return p.get (id); }
    void set (int id, float v) override { p.set (id, v); }
    void pickStyle (int s) override { p.loadStyleDefaults (s); }
    Processor& p;
};

inline juce::String valueText (int id, double v)
{
    switch (id)
    {
        case pPredelay: case pTimeL: case pTimeR:
            return v < 1000 ? juce::String (v, v < 10 ? 1 : 0) + " ms" : juce::String (v / 1000, 2) + " s";
        case pDecay:    return juce::String (v, v < 10 ? 2 : 1) + " s";
        case pHiCut: case pLowCut: return v >= 1000 ? juce::String (v / 1000, 1) + " kHz" : juce::String ((int) std::lround (v)) + " Hz";
        case pModRate:  return juce::String (v, 2) + " Hz";
        case pPitchA: case pPitchB: return (v > 0 ? "+" : "") + juce::String (v, 1) + " st";
        case pFine:     return (v > 0 ? "+" : "") + juce::String ((int) std::lround (v)) + " ct";
        case pMix:      return juce::String ((int) std::lround (v * 100)) + "% wet";
        case pOutput:   return (v > 0 ? "+" : "") + juce::String (v, 1) + " dB";
        case pLoContour: case pProcess: return juce::String (v, 1);
        default:        return juce::String ((int) std::lround (v * 100)) + "%";
    }
}

class UltimateFace final : public juce::Component, private juce::Timer
{
public:
    static constexpr int W = 840, H = 420;

    UltimateFace (Processor& e, UltimateControls& c) : engine (e), controls (c)
    {
        setLookAndFeel (&look);
        static const char* groups[] = { "Reverb", "Delay", "Pitch", "Modulation", "Enhancer" };
        auto groupOf = [] (const Machine& m) { switch (m.prog[0].core) { case Core::reverb: return 0; case Core::delay: return 1; case Core::pitch: return 2; case Core::chorus: return 3; default: return 4; } };
        for (int gi = 0; gi < 5; ++gi)
        {
            style.addSectionHeading (groups[gi]);
            for (int s = 0; s < kMachines; ++s)
                if (groupOf (machines()[(size_t) s]) == gi) style.addItem (juce::String (machines()[(size_t) s].name) + "   " + machines()[(size_t) s].family, s + 1);
        }
        style.onChange = [this] { const int s = style.getSelectedId() - 1; if (s >= 0 && s != (int) controls.get (pStyle)) { controls.pickStyle (s); lastMoved = -1; refreshAll(); } };
        style.setTooltip ("The machine: each is an original design in the spirit of a family of classic studio effects");
        addAndMakeVisible (style);

        for (int k = 0; k < kPrograms; ++k)
        {
            auto& b = programs[(size_t) k];
            b.setClickingTogglesState (false);
            b.onClick = [this, k] { controls.begin (pProgram); controls.set (pProgram, (float) k); controls.end (pProgram); lastMoved = -1; refreshAll(); };
            addAndMakeVisible (b);
        }
        freeze.setTooltip ("Freeze / hold: the reverb or the loop keeps going without the input");
        freeze.onClick = [this] { controls.begin (pFreeze); controls.set (pFreeze, controls.get (pFreeze) > 0.5f ? 0.0f : 1.0f); controls.end (pFreeze); refreshAll(); };
        addAndMakeVisible (freeze);

        for (int id : knobIds())
        {
            auto k = std::make_unique<Knob>();
            auto& s = k->slider;
            const auto& pi = paramInfo()[(size_t) id];
            s.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            s.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 72, 15);
            s.setRange (pi.lo, pi.hi, 0.0);
            if (pi.centre > pi.lo && pi.centre < pi.hi && id != pMix && id != pOutput && id != pPitchA && id != pPitchB && id != pFine) s.setSkewFactorFromMidPoint (pi.centre);
            s.setDoubleClickReturnValue (true, pi.def);
            s.textFromValueFunction = [id] (double v) { return valueText (id, v); };
            s.valueFromTextFunction = [] (const juce::String& t) { return t.retainCharacters ("-0123456789.").getDoubleValue(); };
            s.onDragStart = [this, id] { controls.begin (id); };
            s.onDragEnd = [this, id] { controls.end (id); };
            s.onValueChange = [this, id, &s] { if (! syncing) { controls.set (id, (float) s.getValue()); lastMoved = id; repaint (display); } };
            k->label.setJustificationType (juce::Justification::centred);
            k->label.setFont (juce::FontOptions (10.5f, juce::Font::bold));
            k->label.setColour (juce::Label::textColourId, juce::Colour (0xffd9dde2));
            addAndMakeVisible (s); addAndMakeVisible (k->label);
            s.updateText();
            knobs[(size_t) id] = std::move (k);
        }
        refreshAll();
        setSize (W, H);
        startTimerHz (30);
    }

    ~UltimateFace() override { setLookAndFeel (nullptr); }

    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat();
        // a black anodised rack face with a blue stripe, rack ears with their slots
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff24262b), 0, 0, juce::Colour (0xff141518), 0, b.getHeight(), false));
        g.fillAll();
        for (float x : { 0.0f, b.getWidth() - 14.0f })
        {
            g.setColour (juce::Colour (0xff2e3136)); g.fillRect (x, 0.0f, 14.0f, b.getHeight());
            for (float y : { 22.0f, b.getHeight() - 30.0f })
            {
                g.setColour (juce::Colour (0xff0b0c0e)); g.fillRoundedRectangle (x + 3, y, 8, 14, 4);
            }
        }
        g.setColour (juce::Colour (0xff3a7bd5));
        g.fillRect (14.0f, 58.0f, b.getWidth() - 28.0f, 2.0f);
        g.setColour (juce::Colour (0xffeef0f2));
        g.setFont (juce::FontOptions (26.0f, juce::Font::bold));
        g.drawText ("UltimateFX", 28, 10, 220, 30, juce::Justification::centredLeft);
        g.setFont (juce::FontOptions (11.0f));
        g.setColour (juce::Colour (0xff6ea4ea));
        g.drawText ("uFx Audio  |  13 classic effects in one", 30, 38, 280, 14, juce::Justification::centredLeft);

        const auto& v = engine.voice();
        g.setColour (juce::Colour (0xffaab0b8));
        g.setFont (juce::FontOptions (12.0f, juce::Font::italic));
        g.drawText (juce::String (v.family) + ", in the spirit of " + v.tribute, 28, 66, 560, 16, juce::Justification::centredLeft);

        paintDisplay (g, display.toFloat());
        paintBar (g, inArea.toFloat(), inLevel, "IN");
        paintBar (g, outArea.toFloat(), outLevel, "OUT");
    }

    void resized() override
    {
        style.setBounds (330, 18, 340, 26);
        auto keys = juce::Rectangle<int> (28, 88, 600, 24);
        for (auto& b : programs) if (b.isVisible()) { b.setBounds (keys.removeFromLeft (88)); keys.removeFromLeft (6); }
        if (freeze.isVisible()) freeze.setBounds (keys.removeFromLeft (80));
        display = { 640, 70, 180, 66 };
        inArea = { 640, 146, 85, 10 };
        outArea = { 735, 146, 85, 10 };

        std::vector<Knob*> shown;
        for (int id : knobIds()) if (knobs[(size_t) id]->slider.isVisible()) shown.push_back (knobs[(size_t) id].get());
        const int perRow = 8, w = 96, h = 116;
        for (size_t i = 0; i < shown.size(); ++i)
        {
            const int row = (int) i / perRow, col = (int) i % perRow;
            const int x = 28 + col * (w + 2), y = 166 + row * (h + 4);
            shown[i]->label.setBounds (x, y, w, 14);
            shown[i]->slider.setBounds (x, y + 14, w, h - 20);
        }
    }

private:
    struct Knob { juce::Slider slider; juce::Label label; };
    struct Look final : juce::LookAndFeel_V4
    {
        Look()
        {
            setColour (juce::Slider::textBoxTextColourId, juce::Colour (0xffe8ebef));
            setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff101114));
            setColour (juce::ComboBox::outlineColourId, juce::Colour (0xff4a4f56));
            setColour (juce::TextButton::buttonColourId, juce::Colour (0xff30333a));
            setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff3a7bd5));
        }
        void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float a0, float a1, juce::Slider&) override
        {
            const auto r = juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (6).withSizeKeepingCentre (std::min (w, h) - 14.0f, std::min (w, h) - 14.0f);
            const auto c = r.getCentre(); const float rad = r.getWidth() * 0.5f;
            g.setColour (juce::Colour (0xff5c626a));
            for (int i = 0; i <= 10; ++i)
            {
                const float a = a0 + (a1 - a0) * (float) i / 10.0f;
                g.drawLine (c.x + std::sin (a) * (rad + 2), c.y - std::cos (a) * (rad + 2), c.x + std::sin (a) * (rad + 5), c.y - std::cos (a) * (rad + 5), 1.0f);
            }
            juce::Path arc; arc.addCentredArc (c.x, c.y, rad + 3, rad + 3, 0, a0, a0 + (a1 - a0) * pos, true);
            g.setColour (juce::Colour (0xff3a7bd5)); g.strokePath (arc, juce::PathStrokeType (2.0f));
            // a soft-touch grey knob with a white line, as on the rack units of the 80s
            g.setColour (juce::Colours::black.withAlpha (0.5f)); g.fillEllipse (r.translated (1.5f, 2.5f));
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xff5a5e65), c.x, r.getY(), juce::Colour (0xff2a2c30), c.x, r.getBottom(), false));
            g.fillEllipse (r);
            g.setColour (juce::Colour (0xff1a1b1e)); g.drawEllipse (r, 1.0f);
            const float a = a0 + (a1 - a0) * pos;
            g.setColour (juce::Colour (0xfff2f2ee));
            g.drawLine (c.x + std::sin (a) * rad * 0.3f, c.y - std::cos (a) * rad * 0.3f, c.x + std::sin (a) * rad * 0.9f, c.y - std::cos (a) * rad * 0.9f, 2.2f);
        }
    };

    Processor& engine;
    UltimateControls& controls;
    Look look;
    juce::ComboBox style;
    std::array<juce::TextButton, kPrograms> programs;
    juce::TextButton freeze;
    std::array<std::unique_ptr<Knob>, kParams> knobs;
    juce::Rectangle<int> display, inArea, outArea;
    float inLevel = 0, outLevel = 0;
    bool syncing = false;
    int shownStyle = -1, shownProgram = -1, lastMoved = -1;

    // which knobs a machine and program have, and what they are called there
    void layoutFor (const Machine& m, int pg)
    {
        auto show = [this] (int id, const char* label) { knobs[(size_t) id]->slider.setVisible (label != nullptr); knobs[(size_t) id]->label.setVisible (label != nullptr);
                                                         if (label != nullptr) knobs[(size_t) id]->label.setText (label, juce::dontSendNotification); };
        for (int id : knobIds()) show (id, nullptr);
        const auto& p = m.prog[(size_t) std::clamp (pg, 0, m.programs - 1)];
        bool hasFreeze = false;
        switch (p.core)
        {
            case Core::reverb:
                show (pPredelay, "PRE-DELAY"); show (pDecay, p.envelope != 0 ? "GATE TIME" : "DECAY"); show (pSize, "SIZE"); show (pDiffusion, "DIFFUSION");
                show (pHiCut, "HIGH CUT"); show (pLowCut, "LOW CUT"); show (pModRate, "MOD RATE"); show (pModDepth, "MOD DEPTH");
                if (m.vintage > 0) show (pCharacter, "CHARACTER");
                show (pWidth, "WIDTH"); show (pMix, "MIX"); show (pOutput, "OUTPUT");
                hasFreeze = p.envelope == 0;
                break;
            case Core::delay:
                if (p.delayMode == 3) { show (pModRate, "SWEEP RATE"); show (pModDepth, "SWEEP DEPTH"); show (pFeedback, "FEEDBACK"); }
                else
                {
                    show (pTimeL, p.delayMode == 2 ? "DOUBLE L" : "TIME L"); show (pTimeR, p.delayMode == 2 ? "DOUBLE R" : "TIME R");
                    if (p.delayMode != 2) show (pFeedback, "FEEDBACK");
                    show (pModRate, "MOD RATE"); show (pModDepth, "MOD DEPTH");
                }
                if (p.delayMode == 1) { show (pPitchA, "PITCH"); show (pFine, "FINE"); }
                show (pHiCut, "HIGH CUT"); show (pLowCut, "LOW CUT");
                if (m.vintage > 0) show (pCharacter, "CHARACTER");
                show (pWidth, "WIDTH"); show (pMix, "MIX"); show (pOutput, "OUTPUT");
                hasFreeze = p.delayMode == 4;
                break;
            case Core::pitch:
                if (p.pitchMode != 1) { show (pPitchA, "PITCH A"); show (pPitchB, p.pitchMode == 3 ? nullptr : "PITCH B"); }
                show (pFine, p.pitchMode == 1 ? "DETUNE" : "FINE");
                if (p.pitchMode >= 2) { show (pTimeL, "DELAY"); show (pFeedback, "FEEDBACK"); show (pHiCut, "HIGH CUT"); }
                show (pLowCut, "LOW CUT");
                show (pWidth, "WIDTH"); show (pMix, "MIX"); show (pOutput, "OUTPUT");
                break;
            case Core::chorus:
                show (pModRate, "RATE"); show (pModDepth, "DEPTH"); show (pHiCut, "TONE");
                if (m.vintage > 0) show (pCharacter, "CHARACTER");
                show (pWidth, "WIDTH"); show (pMix, "MIX"); show (pOutput, "OUTPUT");
                break;
            case Core::enhancer:
                show (pLoContour, "LO CONTOUR"); show (pProcess, "PROCESS"); show (pMix, "MIX"); show (pOutput, "OUTPUT");
                break;
        }
        for (int k = 0; k < kPrograms; ++k)
        {
            auto& b = programs[(size_t) k];
            b.setVisible (k < m.programs && m.programs > 1);
            if (k < m.programs) b.setButtonText (m.prog[(size_t) k].name);
            b.setToggleState (k == pg, juce::dontSendNotification);
        }
        freeze.setVisible (hasFreeze);
        freeze.setButtonText (p.core == Core::delay ? "HOLD" : "FREEZE");
    }

    void refreshAll()
    {
        const int s = (int) controls.get (pStyle), pg = (int) controls.get (pProgram);
        style.setSelectedId (s + 1, juce::dontSendNotification);
        layoutFor (machines()[(size_t) juce::jlimit (0, kMachines - 1, s)], pg);
        syncKnobs();
        freeze.setToggleState (controls.get (pFreeze) > 0.5f, juce::dontSendNotification);
        shownStyle = s; shownProgram = pg;
        resized(); repaint();
    }

    void syncKnobs()
    {
        syncing = true;
        for (int id : knobIds())
        {
            auto& sl = knobs[(size_t) id]->slider;
            const float v = controls.get (id);
            if (! sl.isMouseButtonDown() && std::abs ((float) sl.getValue() - v) > 1e-6f) { sl.setValue (v, juce::dontSendNotification); sl.updateText(); }
        }
        syncing = false;
    }

    void timerCallback() override
    {
        if ((int) controls.get (pStyle) != shownStyle || (int) controls.get (pProgram) != shownProgram) refreshAll();
        else syncKnobs();
        freeze.setToggleState (controls.get (pFreeze) > 0.5f, juce::dontSendNotification);
        inLevel = std::max (engine.inPeak.load(), inLevel * 0.85f);
        outLevel = std::max (engine.outPeak.load(), outLevel * 0.85f);
        repaint (inArea.expanded (2, 14)); repaint (outArea.expanded (2, 14));
    }

    // the green display: machine and program, then the control you last moved (or the decay or time)
    void paintDisplay (juce::Graphics& g, juce::Rectangle<float> r)
    {
        g.setColour (juce::Colour (0xff050806)); g.fillRoundedRectangle (r, 4);
        g.setColour (juce::Colour (0xff2b3a2e)); g.drawRoundedRectangle (r.reduced (0.5f), 4, 1.0f);
        auto t = r.reduced (8, 6);
        const auto& m = engine.voice();
        const auto& p = engine.currentProgram();
        const auto green = juce::Colour (0xff7dff9a);
        g.setColour (green);
        g.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 13.0f, juce::Font::bold));
        g.drawText (juce::String (m.name).toUpperCase(), t.removeFromTop (17), juce::Justification::centredLeft, true);
        g.setColour (green.withAlpha (0.8f));
        g.drawText (m.programs > 1 ? juce::String ("PRG ") + juce::String (engine.program() + 1) + " " + juce::String (p.name).toUpperCase() : juce::String (p.name).toUpperCase(),
                    t.removeFromTop (17), juce::Justification::centredLeft, true);
        int id = lastMoved;
        if (id < 0) id = p.core == Core::reverb ? pDecay : p.core == Core::delay ? pTimeL : p.core == Core::pitch ? pPitchA : p.core == Core::chorus ? pModDepth : pProcess;
        g.setColour (green);
        const juce::String name = knobs[(size_t) id] != nullptr ? knobs[(size_t) id]->label.getText() : juce::String (paramInfo()[(size_t) id].name).toUpperCase();
        g.drawText (name + " " + valueText (id, controls.get (id)), t.removeFromTop (17), juce::Justification::centredLeft, true);
    }

    static void paintBar (juce::Graphics& g, juce::Rectangle<float> r, float level, const char* name)
    {
        g.setColour (juce::Colour (0xff0e0f11)); g.fillRoundedRectangle (r, 2);
        const float db = gainToDb (level);
        const float w = juce::jmap (std::clamp (db, -48.0f, 6.0f), -48.0f, 6.0f, 0.0f, r.getWidth() - 2);
        g.setColour (db > -0.5f ? juce::Colour (0xffd8402f) : db > -12 ? juce::Colour (0xffe0b040) : juce::Colour (0xff5fbf6a));
        g.fillRect (r.getX() + 1, r.getY() + 1, w, r.getHeight() - 2);
        g.setColour (juce::Colour (0xffaab0b8));
        g.setFont (juce::FontOptions (9.0f, juce::Font::bold));
        g.drawText (name, r.translated (0, 11).withHeight (12), juce::Justification::centred);
    }
};
}
