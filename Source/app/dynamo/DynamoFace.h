#pragma once

// TheDynamo's faceplate: the style picker, its mode keys, the knobs the style uses, and a gain-reduction VU with input
// and output meters. The same component is the VST3 plugin's editor and the Modular DAW unit's window; it talks to
// its controls through DynamoControls, so the plugin can route changes through its host parameters and the DAW can
// set the engine directly.
#include <juce_gui_basics/juce_gui_basics.h>
#include "dsp/DynamoEngine.h"

namespace dynamo
{
enum ParamId { pStyle, pMode, pInput, pThreshold, pRatio, pAttack, pRelease, pOutput, pMix, pCharacter, pScHpf, pLink,
               pRange, pHold, pAttackAmt, pSustainAmt, pAutoRelease, pMakeup, kParams };   // new ones go at the end

struct ParamInfo { const char* id; const char* name; float lo, hi, def, centre; const char* unit; };
inline const std::array<ParamInfo, kParams>& paramInfo()
{
    static const std::array<ParamInfo, kParams> p { {
        { "style", "Style", 0, kStyles - 1, 9, 0, "" },
        { "mode", "Mode", 0, 3, 0, 0, "" },
        { "input", "Input", -24, 24, 0, 0, "dB" },
        { "threshold", "Threshold", -60, 0, -18, -20, "dB" },
        { "ratio", "Ratio", 1, 20, 4, 4, ":1" },
        { "attack", "Attack", 0.02f, 200, 10, 5, "ms" },
        { "release", "Release", 20, 5000, 250, 300, "ms" },
        { "output", "Output", -24, 24, 0, 0, "dB" },
        { "mix", "Mix", 0, 1, 1, 0.5f, "" },
        { "character", "Character", 0, 1, 0.5f, 0.5f, "" },
        { "schpf", "Sidechain HPF", 0, 500, 0, 100, "Hz" },
        { "link", "Stereo link", 0, 1, 1, 0.5f, "" },
        { "range", "Range", 0, 80, 40, 30, "dB" },
        { "hold", "Hold", 0, 500, 50, 50, "ms" },
        { "attackamt", "Attack amount", -1, 1, 0, 0, "" },
        { "sustainamt", "Sustain amount", -1, 1, 0, 0, "" },
        { "autorelease", "Auto release", 0, 1, 0, 0, "" },
        { "makeup", "Makeup", 0, 30, 0, 0, "dB" },
    } };
    return p;
}

// reads and writes the engine's controls by ParamId
inline std::atomic<float>* floatParam (Processor& p, int id)
{
    switch (id)
    {
        case pInput: return &p.inputDb;       case pThreshold: return &p.thresholdDb; case pRatio: return &p.ratio;
        case pAttack: return &p.attackMs;     case pRelease: return &p.releaseMs;     case pOutput: return &p.outputDb;
        case pMix: return &p.mix;             case pCharacter: return &p.character;   case pScHpf: return &p.scHpfHz;
        case pLink: return &p.link;           case pRange: return &p.rangeDb;         case pHold: return &p.holdMs;
        case pAttackAmt: return &p.attackAmt; case pSustainAmt: return &p.sustainAmt; case pMakeup: return &p.makeupDb;
        default: return nullptr;
    }
}
inline float getParam (Processor& p, int id)
{
    if (id == pStyle) return (float) p.style.load();
    if (id == pMode) return (float) p.mode.load();
    if (id == pAutoRelease) return p.autoRelease.load() ? 1.0f : 0.0f;
    auto* f = floatParam (p, id);
    return f != nullptr ? f->load() : 0.0f;
}
inline void setParam (Processor& p, int id, float v)
{
    if (id == pStyle) { p.style = juce::jlimit (0, kStyles - 1, (int) std::lround (v)); return; }
    if (id == pMode) { p.mode = juce::jlimit (0, 3, (int) std::lround (v)); return; }
    if (id == pAutoRelease) { p.autoRelease = v > 0.5f; return; }
    if (auto* f = floatParam (p, id)) *f = v;
}

// the knobs, in the order they sit on the face (Makeup after the compression controls, then Output and the rest)
inline const std::array<int, 15>& knobIds()
{
    static const std::array<int, 15> k { pInput, pThreshold, pRatio, pAttack, pRelease, pRange, pHold, pAttackAmt, pSustainAmt,
                                         pMakeup, pOutput, pMix, pCharacter, pScHpf, pLink };
    return k;
}

struct DynamoControls
{
    virtual ~DynamoControls() = default;
    virtual float get (int id) = 0;
    virtual void set (int id, float v) = 0;
    virtual void begin (int) {}
    virtual void end (int) {}
    virtual void pickStyle (int s) = 0;   // a new style with its own starting settings
};

// straight onto the engine (the Modular DAW unit)
struct DirectControls final : DynamoControls
{
    explicit DirectControls (Processor& e) : p (e) {}
    float get (int id) override { return getParam (p, id); }
    void set (int id, float v) override { setParam (p, id, v); }
    void pickStyle (int s) override { p.loadStyleDefaults (s); }
    Processor& p;
};

class DynamoFace final : public juce::Component, private juce::Timer
{
public:
    DynamoFace (Processor& e, DynamoControls& c) : engine (e), controls (c)
    {
        setLookAndFeel (&look);
        auto& vs = voices();
        juce::String lastFamily;
        int group = 0;
        static const char* groups[] = { "Tube", "Optical", "FET", "Diode bridge", "VCA", "Modern", "Gate and shaper" };
        auto groupOf = [] (Engine en) { switch (en) { case Engine::variMu: return 0; case Engine::opto: case Engine::multiband: return 1; case Engine::fet: return 2;
                                                       case Engine::diode: return 3; case Engine::vca: return 4; case Engine::modern: return 5; default: return 6; } };
        for (int gi = 0; gi < 7; ++gi)
        {
            style.addSectionHeading (groups[gi]);
            for (int s = 0; s < kStyles; ++s)
                if (groupOf (vs[(size_t) s].engine) == gi) style.addItem (juce::String (vs[(size_t) s].name) + "   " + vs[(size_t) s].family, s + 1);
        }
        juce::ignoreUnused (lastFamily, group);
        style.onChange = [this] { const int s = style.getSelectedId() - 1; if (s >= 0 && s != (int) controls.get (pStyle)) { controls.pickStyle (s); refreshAll(); } };
        style.setTooltip ("The style: each is an original design in the spirit of a family of classic studio dynamics");
        addAndMakeVisible (style);

        for (int m = 0; m < 4; ++m)
        {
            auto& b = modes[(size_t) m];
            b.setClickingTogglesState (false);
            b.onClick = [this, m] { controls.begin (pMode); controls.set (pMode, (float) m); controls.end (pMode); refreshAll(); };
            addAndMakeVisible (b);
        }
        autoRel.setButtonText ("AUTO REL");
        autoRel.setTooltip ("Program-dependent release: short peaks recover fast, sustained squeeze slowly");
        autoRel.onClick = [this] { controls.begin (pAutoRelease); controls.set (pAutoRelease, controls.get (pAutoRelease) > 0.5f ? 0.0f : 1.0f); controls.end (pAutoRelease); refreshAll(); };
        addAndMakeVisible (autoRel);

        for (int id : knobIds())
        {
            auto k = std::make_unique<Knob>();
            auto& s = k->slider;
            const auto& pi = paramInfo()[(size_t) id];
            s.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            s.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 74, 16);
            s.setRange (pi.lo, pi.hi, 0.0);
            if (pi.centre > pi.lo && pi.centre < pi.hi && id != pMix && id != pLink && id != pCharacter) s.setSkewFactorFromMidPoint (pi.centre);
            s.setDoubleClickReturnValue (true, pi.def);
            s.textFromValueFunction = [id] (double v) { return text (id, v); };
            s.valueFromTextFunction = [] (const juce::String& t) { return t.retainCharacters ("-0123456789.").getDoubleValue(); };
            s.onDragStart = [this, id] { controls.begin (id); };
            s.onDragEnd = [this, id] { controls.end (id); };
            s.onValueChange = [this, id, &s] { if (! syncing) controls.set (id, (float) s.getValue()); };
            k->label.setJustificationType (juce::Justification::centred);
            k->label.setFont (juce::FontOptions (11.0f, juce::Font::bold));
            k->label.setColour (juce::Label::textColourId, juce::Colour (0xffd9dde2));
            addAndMakeVisible (s); addAndMakeVisible (k->label);
            s.updateText();
            knobs[(size_t) id] = std::move (k);
        }
        refreshAll();
        setSize (780, 400);
        startTimerHz (30);
    }

    ~DynamoFace() override { setLookAndFeel (nullptr); }

    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat();
        // a brushed dark-steel face with a copper stripe, screws in the corners
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff2b2f35), 0, 0, juce::Colour (0xff1a1c20), 0, b.getHeight(), false));
        g.fillAll();
        juce::Random rnd (7);
        for (int i = 0; i < 260; ++i)
        {
            g.setColour (juce::Colours::white.withAlpha (0.012f + rnd.nextFloat() * 0.015f));
            const float y = rnd.nextFloat() * b.getHeight();
            g.drawHorizontalLine ((int) y, 0, b.getWidth());
        }
        g.setColour (juce::Colour (0xffb8743a));
        g.fillRect (0.0f, 58.0f, b.getWidth(), 3.0f);
        for (auto p : { juce::Point<float> (10, 10), { b.getWidth() - 10, 10 }, { 10, b.getHeight() - 10 }, { b.getWidth() - 10, b.getHeight() - 10 } })
        {
            g.setColour (juce::Colour (0xff6c727a)); g.fillEllipse (p.x - 5, p.y - 5, 10, 10);
            g.setColour (juce::Colour (0xff2a2d31)); g.drawLine (p.x - 3, p.y - 3, p.x + 3, p.y + 3, 1.4f);
        }
        g.setColour (juce::Colour (0xffeef0f2));
        g.setFont (juce::FontOptions (26.0f, juce::Font::bold));
        g.drawText ("TheDynamo", 24, 10, 220, 30, juce::Justification::centredLeft);
        g.setFont (juce::FontOptions (11.0f));
        g.setColour (juce::Colour (0xffb8743a));
        g.drawText ("uFx Audio  |  23 dynamics in one", 26, 38, 260, 14, juce::Justification::centredLeft);

        const auto& v = engine.voice();
        g.setColour (juce::Colour (0xffaab0b8));
        g.setFont (juce::FontOptions (12.0f, juce::Font::italic));
        g.drawText (juce::String (v.family) + ", in the spirit of " + v.tribute, 24, 66, 520, 16, juce::Justification::centredLeft);

        paintVu (g, vuArea.toFloat());
        paintBar (g, inArea.toFloat(), inLevel, "IN");
        paintBar (g, outArea.toFloat(), outLevel, "OUT");
    }

    void resized() override
    {
        style.setBounds (290, 18, 330, 26);
        auto keys = juce::Rectangle<int> (24, 88, 520, 24);
        for (auto& m : modes) if (m.isVisible()) { m.setBounds (keys.removeFromLeft (100)); keys.removeFromLeft (6); }
        if (autoRel.isVisible()) autoRel.setBounds (keys.removeFromLeft (86));
        vuArea = { 586, 76, 170, 110 };
        inArea = { 586, 196, 80, 12 };
        outArea = { 676, 196, 80, 12 };

        std::vector<Knob*> shown;
        for (int id : knobIds()) if (knobs[(size_t) id]->slider.isVisible()) shown.push_back (knobs[(size_t) id].get());
        const int perRow = 6, w = 88, h = 120;
        for (size_t i = 0; i < shown.size(); ++i)
        {
            const int row = (int) i / perRow, col = (int) i % perRow;
            const int x = 24 + col * (w + 4), y = 124 + row * (h + 6);
            shown[i]->label.setBounds (x, y, w, 14);
            shown[i]->slider.setBounds (x, y + 14, w, h - 18);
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
            setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff15171a));
            setColour (juce::ComboBox::outlineColourId, juce::Colour (0xff4a4f56));
            setColour (juce::TextButton::buttonColourId, juce::Colour (0xff32363c));
            setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffb8743a));
        }
        void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float a0, float a1, juce::Slider&) override
        {
            const auto r = juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (6).withSizeKeepingCentre (std::min (w, h) - 12.0f, std::min (w, h) - 12.0f);
            const auto c = r.getCentre(); const float rad = r.getWidth() * 0.5f;
            // the scale
            g.setColour (juce::Colour (0xff6c727a));
            for (int i = 0; i <= 10; ++i)
            {
                const float a = a0 + (a1 - a0) * (float) i / 10.0f;
                g.drawLine (c.x + std::sin (a) * (rad + 1), c.y - std::cos (a) * (rad + 1), c.x + std::sin (a) * (rad + 5), c.y - std::cos (a) * (rad + 5), 1.0f);
            }
            juce::Path arc; arc.addCentredArc (c.x, c.y, rad + 3, rad + 3, 0, a0, a0 + (a1 - a0) * pos, true);
            g.setColour (juce::Colour (0xffb8743a)); g.strokePath (arc, juce::PathStrokeType (2.0f));
            // a machined black knob with a skirt
            g.setColour (juce::Colours::black.withAlpha (0.5f)); g.fillEllipse (r.translated (1.5f, 2.5f));
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xff4a4f56), c.x, r.getY(), juce::Colour (0xff101113), c.x, r.getBottom(), false));
            g.fillEllipse (r);
            const auto cap = r.reduced (rad * 0.22f);
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xff3a3e44), c.x, cap.getY(), juce::Colour (0xff1c1e21), c.x, cap.getBottom(), false));
            g.fillEllipse (cap);
            const float a = a0 + (a1 - a0) * pos;
            g.setColour (juce::Colour (0xfff2f2ee));
            g.drawLine (c.x + std::sin (a) * rad * 0.25f, c.y - std::cos (a) * rad * 0.25f, c.x + std::sin (a) * rad * 0.92f, c.y - std::cos (a) * rad * 0.92f, 2.4f);
        }
    };

    Processor& engine;
    DynamoControls& controls;
    Look look;
    juce::ComboBox style;
    std::array<juce::TextButton, 4> modes;
    juce::TextButton autoRel;
    std::array<std::unique_ptr<Knob>, kParams> knobs;
    juce::Rectangle<int> vuArea, inArea, outArea;
    float vu = 0, inLevel = 0, outLevel = 0;
    bool syncing = false;
    int shownStyle = -1, shownMode = -1;

    static juce::String text (int id, double v)
    {
        switch (id)
        {
            case pRatio:     return juce::String (v, v < 10 ? 1 : 0) + ":1";
            case pAttack:    return v < 1 ? juce::String ((int) std::lround (v * 1000)) + " us" : juce::String (v, v < 10 ? 1 : 0) + " ms";
            case pRelease:   return v < 1000 ? juce::String ((int) std::lround (v)) + " ms" : juce::String (v / 1000, 2) + " s";
            case pHold:      return juce::String ((int) std::lround (v)) + " ms";
            case pScHpf:     return v < 10 ? juce::String ("Off") : juce::String ((int) std::lround (v)) + " Hz";
            case pMix:       return juce::String ((int) std::lround (v * 100)) + "% wet";
            case pLink:      return juce::String ((int) std::lround (v * 100)) + "%";
            case pCharacter: return juce::String ((int) std::lround (v * 100)) + "%";
            case pAttackAmt: case pSustainAmt: return (v > 0 ? "+" : "") + juce::String ((int) std::lround (v * 100));
            default:         return (v > 0 ? "+" : "") + juce::String (v, 1) + " dB";
        }
    }

    // which knobs a style has, and what they are called on it
    void layoutFor (const Voice& v, int m)
    {
        auto show = [this] (int id, const char* label) { knobs[(size_t) id]->slider.setVisible (label != nullptr); knobs[(size_t) id]->label.setVisible (label != nullptr);
                                                         if (label != nullptr) knobs[(size_t) id]->label.setText (label, juce::dontSendNotification); };
        for (int id : knobIds()) show (id, nullptr);
        const bool fixedRatio = v.ratios[(size_t) std::clamp (m, 0, 3)] != 0;
        switch (v.engine)
        {
            case Engine::gate:
                show (pThreshold, "THRESHOLD"); show (pRange, "RANGE"); show (pAttack, "ATTACK"); show (pHold, "HOLD");
                show (pRelease, "RELEASE"); show (pScHpf, "KEY HPF"); show (pOutput, "OUTPUT"); show (pMix, "MIX");
                break;
            case Engine::transient:
                show (pAttackAmt, "ATTACK"); show (pSustainAmt, "SUSTAIN"); show (pOutput, "OUTPUT"); show (pMix, "MIX");
                break;
            default:
                show (pInput, "INPUT");
                show (pThreshold, v.engine == Engine::opto ? "PEAK REDUCTION" : "THRESHOLD");
                if (! fixedRatio) show (pRatio, "RATIO");
                show (pAttack, "ATTACK"); show (pRelease, v.engine == Engine::diode ? "RECOVERY" : "RELEASE");
                show (pMakeup, "MAKEUP");
                show (pOutput, "OUTPUT");
                show (pMix, "MIX"); show (pCharacter, v.colour == Colour::tape ? "WARMTH" : v.colour == Colour::tube ? "TUBE" : "COLOUR");
                show (pScHpf, "SC HPF"); show (pLink, "LINK");
                break;
        }
        for (int k = 0; k < 4; ++k)
        {
            auto& b = modes[(size_t) k];
            b.setVisible (v.modeNames[k] != nullptr);
            if (v.modeNames[k] != nullptr) b.setButtonText (v.modeNames[k]);
            b.setToggleState (k == m, juce::dontSendNotification);
        }
        autoRel.setVisible (v.engine != Engine::gate && v.engine != Engine::transient);
    }

    void refreshAll()
    {
        const int s = (int) controls.get (pStyle), m = (int) controls.get (pMode);
        style.setSelectedId (s + 1, juce::dontSendNotification);
        layoutFor (voices()[(size_t) juce::jlimit (0, kStyles - 1, s)], m);
        syncKnobs();
        autoRel.setToggleState (controls.get (pAutoRelease) > 0.5f, juce::dontSendNotification);
        shownStyle = s; shownMode = m;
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
        if ((int) controls.get (pStyle) != shownStyle || (int) controls.get (pMode) != shownMode) refreshAll();
        else syncKnobs();
        autoRel.setToggleState (controls.get (pAutoRelease) > 0.5f, juce::dontSendNotification);
        vu += (engine.grDb.load() - vu) * 0.25f;
        inLevel = std::max (engine.inPeak.load(), inLevel * 0.85f);
        outLevel = std::max (engine.outPeak.load(), outLevel * 0.85f);
        repaint (vuArea.expanded (2)); repaint (inArea.expanded (2, 14)); repaint (outArea.expanded (2, 14));
    }

    void paintVu (juce::Graphics& g, juce::Rectangle<float> r)
    {
        g.setColour (juce::Colour (0xff0e0f11)); g.fillRoundedRectangle (r, 4);
        auto face = r.reduced (5);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xfff3e7c4), face.getCentreX(), face.getY(), juce::Colour (0xffd9c690), face.getCentreX(), face.getBottom(), false));
        g.fillRoundedRectangle (face, 3);
        const juce::Point<float> pivot (face.getCentreX(), face.getBottom() + 18);
        const float len = face.getHeight() + 6;
        auto angle = [] (float db) { return juce::jmap (std::clamp (db, 0.0f, 20.0f), 0.0f, 20.0f, 0.75f, -0.75f); };   // 0 dB at the right, as on a GR meter
        g.setFont (juce::FontOptions (9.0f));
        for (float db : { 0.0f, 2.0f, 4.0f, 6.0f, 10.0f, 15.0f, 20.0f })
        {
            const float a = angle (db);
            const auto p1 = pivot + juce::Point<float> (std::sin (a), -std::cos (a)) * (len - 16);
            const auto p2 = pivot + juce::Point<float> (std::sin (a), -std::cos (a)) * (len - 8);
            g.setColour (db >= 10 ? juce::Colour (0xffb0302a) : juce::Colour (0xff2a2a2a));
            g.drawLine ({ p1, p2 }, 1.2f);
            const auto t = pivot + juce::Point<float> (std::sin (a), -std::cos (a)) * (len - 26);
            g.drawText (juce::String ((int) db), juce::Rectangle<float> (16, 10).withCentre (t), juce::Justification::centred);
        }
        g.setColour (juce::Colour (0xff3a3a3a));
        g.drawText ("GAIN REDUCTION dB", face.removeFromBottom (14), juce::Justification::centred);
        const float a = angle (vu);
        g.saveState();
        g.reduceClipRegion (r.reduced (5).toNearestInt());
        g.setColour (juce::Colour (0xff111111));
        g.drawLine ({ pivot, pivot + juce::Point<float> (std::sin (a), -std::cos (a)) * (len - 4) }, 1.6f);
        g.restoreState();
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
        g.drawText (name, r.translated (0, 12).withHeight (12), juce::Justification::centred);
    }
};
}
