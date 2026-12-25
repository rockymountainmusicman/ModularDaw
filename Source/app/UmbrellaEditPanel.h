#pragma once
#include "UmbrellaEdit.h"
#include "UmbrellaLook.h"

// what the Edit step shows: the plate with the tone, the EQ's four handles and what the compressor does, and the controls beside it
namespace umbrella::look
{
    class EditPlate final : public juce::Component
    {
    public:
        std::function<void()> changed;
        juce::TextButton original { "Original" }, changedB { "Edited" }, listen { "Listen" };

        EditPlate()
        {
            for (auto* b : { &original, &changedB }) { b->setClickingTogglesState (true); b->setRadioGroupId (4); b->setColour (juce::TextButton::buttonOnColourId, yellow); b->setColour (juce::TextButton::textColourOnId, ink); }
            changedB.setToggleState (true, juce::dontSendNotification);
            listen.setTooltip ("Plays eight seconds of the capture. Switch between the two while it plays: both are equally loud, so you hear the tone and not the level.");
            for (auto* b : { &original, &changedB, &listen }) addAndMakeVisible (*b);
            tone.fill (-60.0f); eq.fill (0.0f);
        }
        bool hearsEdit() const { return changedB.getToggleState(); }
        const EditSettings& settings() const { return now; }

        void show (const XRay::Curve& c) { tone = c; level.fill (0); cut.fill (0); repaint(); }
        void show (const Edited& e) { level = e.level; cut = e.cut; repaint(); }
        void set (const EditSettings& s) { now = s; eq = edit::response (s); repaint(); }

        void resized() override
        {
            auto r = getLocalBounds().reduced (16, 14).removeFromTop (26);
            original.setBounds (r.removeFromLeft (72)); r.removeFromLeft (4);
            changedB.setBounds (r.removeFromLeft (64)); r.removeFromLeft (4);
            listen.setBounds (r.removeFromLeft (58));
        }

        void mouseMove (const juce::MouseEvent& e) override { const int o = handleAt (e.position); if (o != over) { over = o; setMouseCursor (o >= 0 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor); repaint(); } }
        void mouseExit (const juce::MouseEvent&) override { if (held < 0) { over = -1; repaint(); } }
        void mouseDown (const juce::MouseEvent& e) override { held = isEnabled() ? handleAt (e.position) : -1; if (held >= 0) grip = e.position - spot (held); }
        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (held < 0) return;
            const auto g = graph(); const auto p = e.position - grip;
            auto& b = now.bands[(size_t) held];
            b.hz = XRay::kLow * std::pow (XRay::kHigh / XRay::kLow, juce::jlimit (0.0, 1.0, (double) ((p.x - g.getX()) / g.getWidth())));
            b.dB = juce::jlimit (-EditSettings::kMost, EditSettings::kMost, std::round (20.0 * (g.getCentreY() - p.y) / g.getHeight() * kSpan) / 20.0);
            if (std::abs (b.dB) < 0.3) b.dB = 0;   // it catches at none
            if (changed) changed();
        }
        void mouseUp (const juce::MouseEvent& e) override { held = -1; mouseMove (e); }
        void mouseDoubleClick (const juce::MouseEvent& e) override { if (const int i = handleAt (e.position); i >= 0 && isEnabled()) { now.bands[(size_t) i] = EditSettings {}.bands[(size_t) i]; if (changed) changed(); } }
        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            const int i = held >= 0 ? held : handleAt (e.position);
            if (i < 0 || ! isEnabled()) return;
            auto& b = now.bands[(size_t) i];
            b.q = juce::jlimit (i == 0 || i == EditSettings::kBands - 1 ? 0.4 : 0.3, i == 0 || i == EditSettings::kBands - 1 ? 1.2 : 6.0, b.q * std::pow (2.0, (double) w.deltaY));
            if (changed) changed();
        }

        void paint (juce::Graphics& g) override
        {
            const auto all = getLocalBounds().toFloat();
            g.setColour (plate); g.fillRoundedRectangle (all, 6.0f);
            g.setColour (ink); g.drawRoundedRectangle (all.reduced (1.5f), 6.0f, 3.0f);
            g.setColour (haze.withAlpha (0.45f)); g.drawRoundedRectangle (all.reduced (6.0f), 3.0f, 1.0f);
            paintTone (g);
            paintSqueeze (g);
        }

    private:
        EditSettings now;
        XRay::Curve tone {}, eq {};
        std::array<float, Edited::kDrawn> level {}, cut {};
        int over = -1, held = -1;
        juce::Point<float> grip;
        static constexpr float kSpan = 36.0f, kToneSpan = 66.0f, kToneTop = 18.0f;   // dB from top to bottom for the EQ and for the tone, and how far down the capture's strongest sits

        juce::Rectangle<int> inside() const { return getLocalBounds().reduced (16, 14).withTrimmedTop (34); }
        juce::Rectangle<float> graph() const { return inside().withTrimmedTop (22).withTrimmedBottom (92 + 16 + 10).withTrimmedRight (24).toFloat(); }
        static float across (double hz) { return (float) (std::log (hz / XRay::kLow) / std::log (XRay::kHigh / XRay::kLow)); }
        juce::Point<float> spot (int i) const
        {
            const auto g = graph(); const auto& b = now.bands[(size_t) i];
            return { g.getX() + g.getWidth() * across (b.hz), g.getCentreY() - (float) b.dB / kSpan * g.getHeight() };
        }
        int handleAt (juce::Point<float> p) const
        {
            int best = -1; float near = 16.0f;
            for (int i = 0; i < EditSettings::kBands; ++i) if (const float d = spot (i).getDistanceFrom (p); d < near) { near = d; best = i; }
            return best;
        }
        void label (juce::Graphics& g, juce::Rectangle<int> r, const juce::String& s, bool strong = false, juce::Justification j = juce::Justification::centredLeft)
        { g.setColour (strong ? glow : haze); g.setFont (text (12.5f, strong)); g.drawText (s, r, j); }
        static juce::String hertz (double hz) { return hz >= 1000 ? juce::String (hz / 1000, 1) + " kHz" : juce::String (juce::roundToInt (hz)) + " Hz"; }

        void paintTone (juce::Graphics& g)
        {
            auto head = inside().removeFromTop (18);
            label (g, head, "Tone", true);
            auto key = [&] (const juce::String& s, int w, auto&& draw) { auto b = head.removeFromRight (w); label (g, b.withTrimmedLeft (24), s); draw (b.removeFromLeft (18).toFloat().withSizeKeepingCentre (18, 8)); };
            key ("EQ", 44, [&] (juce::Rectangle<float> b) { g.setColour (yellow); g.fillRect (b.withSizeKeepingCentre (18, 3)); });
            key ("Edited", 72, [&] (juce::Rectangle<float> b) { g.setColour (glow); g.fillRect (b.withSizeKeepingCentre (18, 3)); });
            key ("Original", 80, [&] (juce::Rectangle<float> b) { g.setColour (haze.withAlpha (0.35f)); g.fillRect (b); });

            const auto f = graph();
            auto X = [&] (int p) { return f.getX() + f.getWidth() * (float) p / (XRay::kPoints - 1); };
            auto Y = [&] (float dB) { return f.getCentreY() - f.getHeight() * juce::jlimit (-0.5f, 0.5f, dB / kSpan); };
            for (double hz : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 })
            {
                const float x = f.getX() + f.getWidth() * across (hz);
                g.setColour (haze.withAlpha (0.18f)); g.fillRect (x, f.getY(), 1.0f, f.getHeight());
                label (g, juce::Rectangle<int> ((int) x - 25, (int) f.getBottom(), 50, 16), hz >= 1000 ? juce::String (hz / 1000) + "k" : juce::String (hz), false, juce::Justification::centred);
            }
            for (float dB : { -12.0f, 0.0f, 12.0f })
            {
                g.setColour (haze.withAlpha (dB == 0 ? 0.40f : 0.18f)); g.fillRect (f.getX(), Y (dB), f.getWidth(), 1.0f);
                label (g, juce::Rectangle<int> ((int) f.getRight() + 2, (int) Y (dB) - 8, 24, 16), (dB > 0 ? "+" : "") + juce::String ((int) dB), false, juce::Justification::centredRight);
            }
            auto line = [&] (auto&& at) { juce::Path p; for (int i = 0; i < XRay::kPoints; ++i) { const juce::Point<float> q { X (i), Y (at ((size_t) i)) }; if (i == 0) p.startNewSubPath (q); else p.lineTo (q); } return p; };
            {
                juce::Graphics::ScopedSaveState clip (g);
                g.reduceClipRegion (f.toNearestInt());
                auto its = [&] (float dB) { return kSpan * (0.5f + (dB - kToneTop) / kToneSpan); };   // the tone, on the EQ's scale
                auto under = line ([&] (size_t i) { return its (tone[i]); });
                under.lineTo (f.getRight(), f.getBottom()); under.lineTo (f.getX(), f.getBottom()); under.closeSubPath();
                g.setColour (haze.withAlpha (0.22f)); g.fillPath (under);
                g.setColour (glow); g.strokePath (line ([&] (size_t i) { return its (tone[i] + eq[i]); }), juce::PathStrokeType (2.0f));
                g.setColour (yellow); g.strokePath (line ([&] (size_t i) { return eq[i]; }), juce::PathStrokeType (2.6f));
            }
            for (int i = 0; i < EditSettings::kBands; ++i)
            {
                const auto r = juce::Rectangle<float> (20, 20).withCentre (spot (i));
                g.setColour (i == over || i == held ? glow : yellow); g.fillEllipse (r);
                g.setColour (plate); g.drawEllipse (r, 2.0f);
                g.setFont (text (13.0f, true)); g.drawText (juce::String (i + 1), r, juce::Justification::centred);
            }
            if (const int i = held >= 0 ? held : over; i >= 0)
            {
                const auto& b = now.bands[(size_t) i];
                const char* names[] { "Bass", "Low mids", "High mids", "Treble" };
                const auto at = spot (i);
                auto box = juce::Rectangle<float> (150, 40).withPosition (at.x > f.getCentreX() ? at.x - 164 : at.x + 14, juce::jlimit (f.getY(), f.getBottom() - 40, at.y - 20));
                g.setColour (sheet); g.fillRoundedRectangle (box, 3); g.setColour (ink); g.drawRoundedRectangle (box, 3, 1.2f);
                box.reduce (8, 4);
                g.setFont (text (12.5f, true)); g.drawText (names[i], box.removeFromTop (16), juce::Justification::centredLeft);
                g.setFont (text (12.5f)); g.drawText (hertz (b.hz) + ", " + (b.dB > 0 ? "+" : "") + juce::String (b.dB, 1) + " dB", box, juce::Justification::centredLeft);
            }
        }

        void paintSqueeze (juce::Graphics& g)
        {
            auto r = inside().removeFromBottom (88);
            auto head = r.removeFromTop (18);
            label (g, head, "Compressor", true);
            label (g, head, now.squeeze ? "what it takes off, over eight seconds of playing" : "off", false, juce::Justification::centredRight);
            const auto f = r.withTrimmedTop (2).withTrimmedRight (24).toFloat();
            const float w = f.getWidth() / (float) level.size(), most = 24.0f;
            g.setColour (haze.withAlpha (0.10f)); g.fillRect (f);
            g.setColour (haze.withAlpha (0.35f));
            for (size_t i = 0; i < level.size(); ++i) { const float h = level[i] * f.getHeight(); g.fillRect (f.getX() + w * (float) i, f.getBottom() - h, w, h); }
            label (g, juce::Rectangle<int> ((int) f.getRight() + 2, (int) f.getY() - 3, 24, 16), "0", false, juce::Justification::centredRight);
            label (g, juce::Rectangle<int> ((int) f.getRight() + 2, (int) (f.getY() + f.getHeight() / 2) - 8, 24, 16), "-12", false, juce::Justification::centredRight);
            if (! now.squeeze) return;
            juce::Path p; p.startNewSubPath (f.getTopLeft());
            for (size_t i = 0; i < cut.size(); ++i) p.lineTo (f.getX() + w * ((float) i + 0.5f), f.getY() + f.getHeight() * std::min (1.0f, cut[i] / most));
            p.lineTo (f.getTopRight()); p.closeSubPath();
            g.setColour (yellow.withAlpha (0.55f)); g.fillPath (p);
            g.setColour (yellow); g.strokePath (p, juce::PathStrokeType (1.4f));
        }
    };

    class EditControls final : public juce::Component
    {
    public:
        std::function<void()> changed;

        EditControls()
        {
            struct Row { juce::Slider& s; const char* name; double lo, hi, step, middle, usual; const char* unit; const char* tip; };
            const EditSettings d;
            const Row all[] {
                { lowCut, "Low cut", EditSettings::kCutLow, 400, 1, 90, EditSettings::kCutLow, "", "Takes out the rumble below this. All the way left is off." },
                { highCut, "High cut", 1500, EditSettings::kCutHigh, 10, 7000, EditSettings::kCutHigh, "", "Takes out the fizz above this. All the way right is off." },
                { depth, "Squeeze", 0, 40, 0.5, 20, d.depth, " dB", "How far below the loud notes it starts to work. Further is more." },
                { ratio, "Ratio", 1, 20, 0.1, 4, d.ratio, " : 1", "How hard it holds what goes over" },
                { attack, "Attack", 0.1, 30, 0.1, 6, d.attack, " ms", "How long before it takes hold. Slower lets more of the pick through." },
                { release, "Release", 5, EditSettings::kSlowest, 1, 22, d.release, " ms", "How soon it lets go. It ends at 50 ms because a NAM remembers only an eighth of a second: a slower one couldn't be captured." },
                { peak, "Peak", -12, 0, 0.1, -4, d.peak, " dB", "Where the loudest moment ends up" } };
            size_t i = 0;
            for (auto& r : all)
            {
                onPaper (r.s);
                r.s.setSliderStyle (juce::Slider::LinearHorizontal); r.s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 74, 20);
                r.s.setRange (r.lo, r.hi, r.step); r.s.setSkewFactorFromMidPoint (r.middle);
                r.s.setTextValueSuffix (r.unit); r.s.setDoubleClickReturnValue (true, r.usual); r.s.setTooltip (r.tip);
                r.s.setTitle (r.name);
                names[i++] = { &r.s, r.name };
                addAndMakeVisible (r.s);
            }
            lowCut.textFromValueFunction = [] (double v) { return v <= EditSettings::kCutLow ? juce::String ("Off") : juce::String (juce::roundToInt (v)) + " Hz"; };
            highCut.textFromValueFunction = [] (double v) { return v >= EditSettings::kCutHigh ? juce::String ("Off") : juce::String (v / 1000, 1) + " kHz"; };
            highCut.valueFromTextFunction = [] (const juce::String& t) { const double v = t.getDoubleValue(); return v <= 0 ? EditSettings::kCutHigh : v < 100 ? v * 1000 : v; };
            for (auto* s : { &lowCut, &highCut, &peak }) s->onValueChange = [this] { tell(); };
            for (auto* s : { &depth, &ratio, &attack, &release }) s->onValueChange = [this] { kind.setSelectedId (kOwn, juce::dontSendNotification); tell(); };

            kind.addItem ("Off", kOff);
            for (size_t k = 0; k < kinds.size(); ++k) kind.addItem (kinds[k].name, kFirst + (int) k);
            kind.addItem ("Your own", kOwn);
            kind.setTooltip ("Gentle evens it out, Firm holds it tight, Pumping makes the compressor itself heard");
            kind.onChange = [this]
            {
                if (const int k = kind.getSelectedId() - kFirst; k >= 0 && k < (int) kinds.size())
                { auto& t = kinds[(size_t) k]; depth.setValue (t.depth, juce::dontSendNotification); ratio.setValue (t.ratio, juce::dontSendNotification); attack.setValue (t.attack, juce::dontSendNotification); release.setValue (t.release, juce::dontSendNotification); }
                tell();
            };
            addAndMakeVisible (kind);
            level.setTooltip ("Turns the whole capture up or down until its loudest moment is here. A player that matches loudness by itself will undo it.");
            level.onClick = [this] { tell(); };
            addAndMakeVisible (level);
            again.setTooltip ("Everything back to nothing");
            again.onClick = [this] { now = {}; if (changed) changed(); };
            addAndMakeVisible (again);
            set (now);
        }

        const EditSettings& settings() const { return now; }
        void set (const EditSettings& s)
        {
            now = s;
            const std::pair<juce::Slider*, double> all[] { { &lowCut, s.lowCut }, { &highCut, s.highCut }, { &depth, s.depth }, { &ratio, s.ratio }, { &attack, s.attack }, { &release, s.release }, { &peak, s.peak } };
            for (auto& [c, v] : all) { c->setValue (v, juce::dontSendNotification); c->updateText(); }
            int id = s.squeeze ? kOwn : kOff;
            for (size_t k = 0; k < kinds.size(); ++k) if (auto& t = kinds[k]; s.squeeze && t.depth == s.depth && t.ratio == s.ratio && t.attack == s.attack && t.release == s.release) id = kFirst + (int) k;
            kind.setSelectedId (id, juce::dontSendNotification);
            level.setToggleState (s.normalize, juce::dontSendNotification);
            for (auto* c : { &depth, &ratio, &attack, &release }) c->setEnabled (s.squeeze);
            peak.setEnabled (s.normalize); again.setEnabled (s.any());
            repaint();
        }

        void resized() override
        {
            auto r = getLocalBounds();
            auto row = [&] (juce::Component& c) { c.setBounds (r.removeFromTop (26).withTrimmedLeft (kNames)); r.removeFromTop (3); };
            note = r.removeFromTop (38); r.removeFromTop (6);
            row (lowCut); row (highCut); r.removeFromTop (6); lines[0] = r.getY(); r.removeFromTop (9);
            kindRow = r.removeFromTop (27); kind.setBounds (kindRow.withTrimmedLeft (110)); r.removeFromTop (6);
            row (depth); row (ratio); row (attack); row (release); r.removeFromTop (6); lines[1] = r.getY(); r.removeFromTop (8);
            level.setBounds (r.removeFromTop (26)); r.removeFromTop (3);
            row (peak);
            again.setBounds (getLocalBounds().removeFromBottom (36));
        }
        void paint (juce::Graphics& g) override
        {
            g.setColour (rule); for (int y : lines) g.fillRect (0, y, getWidth(), 1);
            g.setColour (soft); g.setFont (text (13.5f));
            g.drawFittedText ("Drag 1 to 4 on the plate for the EQ. The wheel makes them wider or narrower.", note, juce::Justification::topLeft, 2, 1.0f);
            for (auto& [s, n] : names) { g.setColour (soft.withMultipliedAlpha (s->isEnabled() ? 1.0f : 0.5f)); g.drawText (n, 0, s->getY(), kNames, s->getHeight(), juce::Justification::centredLeft); }
            g.setColour (ink); g.setFont (text (14.5f, true)); g.drawText ("Compressor", kindRow, juce::Justification::centredLeft);
        }

    private:
        struct Kind { const char* name; double depth, ratio, attack, release; };
        static constexpr std::array<Kind, 3> kinds { Kind { "Gentle", 14, 2, 15, 50 }, Kind { "Firm", 20, 4, 5, 40 }, Kind { "Pumping", 30, 12, 1, 50 } };
        static constexpr int kOff = 1, kOwn = 2, kFirst = 10, kNames = 62;
        EditSettings now;
        juce::Slider lowCut, highCut, depth, ratio, attack, release, peak;
        std::array<std::pair<juce::Slider*, const char*>, 7> names {};
        juce::ComboBox kind;
        juce::ToggleButton level { "Normalize" };
        juce::TextButton again { "Start over" };
        juce::Rectangle<int> note, kindRow;
        std::array<int, 2> lines {};

        void tell()
        {
            now.lowCut = lowCut.getValue(); now.highCut = highCut.getValue();
            now.squeeze = kind.getSelectedId() != kOff; now.depth = depth.getValue(); now.ratio = ratio.getValue(); now.attack = attack.getValue(); now.release = release.getValue();
            now.normalize = level.getToggleState(); now.peak = peak.getValue();
            if (changed) changed();
        }
    };
}
