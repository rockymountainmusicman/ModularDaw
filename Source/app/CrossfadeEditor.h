#pragma once

// The crossfade editor (Ctrl F over a highlight on the reel, Umberto, December 26): the two takes either side of a
// join drawn one above the other, the earlier recording and the one laid over it (a punch), with the fade's in and out
// points as two flags to drag and the curve to pick. Apply makes the crossfade (one undo step, Ctrl Z takes it back);
// Apply and listen also rolls the tape from just before it. Every join inside the in and out points is faded the same
// way, so a highlight over a whole punch does both of its edges.
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include "TapeDeck.h"

class CrossfadeEditor final : public juce::Component
{
public:
    CrossfadeEditor (TapeDeck& d, TapeTrack& t, int64_t a, int64_t b) : deck (d), track (t), inAt (a), outAt (b)
    {
        formats.registerBasicFormats();
        const auto joins = deck.joinsIn (track, a, b);
        if (! joins.empty()) { under = peaksFor (*joins.front().under); over = peaksFor (*joins.front().over); join = joins.front().at; joinCount = (int) joins.size(); }
        const int64_t mid = joins.empty() ? (a + b) / 2 : join;
        const int64_t half = std::max<int64_t> ((int64_t) (rate() * 0.06), (int64_t) ((double) std::max (b - mid, mid - a) * 2.2));
        v0 = mid - half; v1 = mid + half;
        reread();

        for (int c = 0; c < Take::kCurves; ++c)
        {
            auto* bt = curveB.add (new juce::TextButton (Take::curveName (c)));
            bt->setClickingTogglesState (true);
            bt->setRadioGroupId (41);
            bt->setToggleState (c == 0, juce::dontSendNotification);
            bt->onClick = [this, c] { curve = c; repaint(); };
            styleKey (*bt);
            addAndMakeVisible (bt);
        }
        for (auto* bt : { &applyB, &listenB, &closeB }) { styleKey (*bt); addAndMakeVisible (*bt); }
        applyB.onClick = [this] { apply (false); };
        listenB.onClick = [this] { apply (true); };
        closeB.onClick = [this] { close(); };
        setSize (820, 420);
    }

    std::function<void (const juce::String&)> onNote;

    void paint (juce::Graphics& g) override
    {
        // a cream panel and dark ink, like a 1940s studio log sheet
        const auto ink = juce::Colour (0xff2a2520), paper = juce::Colour (0xfff1e7d0), rule = juce::Colour (0xffb9a888);
        g.fillAll (paper);
        g.setColour (ink);
        g.setFont (juce::FontOptions (juce::Font::getDefaultSerifFontName(), 20.0f, juce::Font::bold));
        g.drawText ("Crossfade", 16, 8, 300, 26, juce::Justification::centredLeft);
        g.setFont (juce::FontOptions (juce::Font::getDefaultSerifFontName(), 13.0f, juce::Font::plain));
        const double ms = (double) (outAt - inAt) / rate() * 1000.0;
        juce::String head = joinCount == 0 ? juce::String ("No join between two takes inside the highlight: drag the flags over one")
                          : juce::String (ms, ms < 10 ? 1 : 0) + " ms, " + Take::curveName (curve)
                            + (joinCount > 1 ? "  (" + juce::String (joinCount) + " joins inside: each one is faded)" : juce::String());
        g.drawText (head, 16, 32, getWidth() - 32, 18, juce::Justification::centredLeft);

        const auto area = waveArea();
        g.setColour (juce::Colour (0xffe8dcc0)); g.fillRect (area);
        g.setColour (rule); g.drawRect (area, 1.0f);
        const auto top = area.withHeight (area.getHeight() / 2), bottom = area.withTrimmedTop (area.getHeight() / 2);
        g.setColour (rule); g.drawHorizontalLine (bottom.getY(), (float) area.getX(), (float) area.getRight());
        g.setColour (ink.withAlpha (0.7f));
        g.setFont (juce::FontOptions (juce::Font::getDefaultSerifFontName(), 11.0f, juce::Font::italic));
        g.drawText ("Earlier recording", top.reduced (6, 2), juce::Justification::topLeft);
        g.drawText ("Recording laid over it", bottom.reduced (6, 2), juce::Justification::topLeft);

        // the fade region and both curves
        const float x0 = xOf (inAt), x1 = xOf (outAt);
        g.setColour (juce::Colour (0x33b87333)); g.fillRect (juce::Rectangle<float> (x0, (float) area.getY(), x1 - x0, (float) area.getHeight()));
        drawWave (g, top, underCols, juce::Colour (0xff5b6b78));
        drawWave (g, bottom, overCols, juce::Colour (0xff8a4b2a));
        if (x1 > x0)
        {
            juce::Path down, up;
            for (int i = 0; i <= 40; ++i)
            {
                const float f = (float) i / 40.0f, x = x0 + (x1 - x0) * f;
                const float gIn = Take::fadeShape (curve, f), gOut = Take::fadeShape (curve, 1.0f - f);
                const float yu = (float) top.getBottom() - gOut * (float) (top.getHeight() - 6);
                const float yo = (float) bottom.getBottom() - gIn * (float) (bottom.getHeight() - 6);
                if (i == 0) { down.startNewSubPath (x, yu); up.startNewSubPath (x, yo); } else { down.lineTo (x, yu); up.lineTo (x, yo); }
            }
            g.setColour (ink); g.strokePath (down, juce::PathStrokeType (2.0f)); g.strokePath (up, juce::PathStrokeType (2.0f));
        }
        if (joinCount > 0)
        {
            g.setColour (ink.withAlpha (0.5f));
            const float xj = xOf (join);
            for (float y = (float) area.getY(); y < (float) area.getBottom(); y += 6.0f) g.drawLine (xj, y, xj, y + 3.0f, 1.0f);
        }
        // the in and out flags
        for (auto [x, label] : { std::pair { x0, "IN" }, std::pair { x1, "OUT" } })
        {
            g.setColour (ink); g.fillRect (x - 1.0f, (float) area.getY() - 14.0f, 2.0f, (float) area.getHeight() + 14.0f);
            juce::Path flag; flag.addTriangle (x, (float) area.getY() - 16.0f, x + (label[0] == 'I' ? 14.0f : -14.0f), (float) area.getY() - 10.0f, x, (float) area.getY() - 4.0f);
            g.setColour (juce::Colour (0xffb87333)); g.fillPath (flag);
            g.setColour (ink); g.setFont (juce::FontOptions (juce::Font::getDefaultSerifFontName(), 10.0f, juce::Font::bold));
            g.drawText (label, juce::Rectangle<float> (label[0] == 'I' ? x + 2.0f : x - 32.0f, (float) area.getY() - 30.0f, 30.0f, 12.0f),
                        label[0] == 'I' ? juce::Justification::centredLeft : juce::Justification::centredRight);
        }
        g.setColour (ink.withAlpha (0.7f));
        g.setFont (juce::FontOptions (juce::Font::getDefaultSerifFontName(), 11.5f, juce::Font::plain));
        g.drawText ("Drag the IN and OUT flags. Roll the wheel to zoom. Ctrl Z after Apply takes the crossfade back.",
                    16, area.getBottom() + 6, getWidth() - 32, 16, juce::Justification::centredLeft);
    }

    void resized() override
    {
        if ((int) underCols.size() != std::max (1, waveArea().getWidth())) reread();   // the columns follow the width
        auto r = getLocalBounds().reduced (16, 12).removeFromBottom (30);
        closeB.setBounds (r.removeFromRight (90)); r.removeFromRight (8);
        listenB.setBounds (r.removeFromRight (140)); r.removeFromRight (8);
        applyB.setBounds (r.removeFromRight (90)); r.removeFromRight (20);
        for (auto* bt : curveB) { bt->setBounds (r.removeFromLeft (92)); r.removeFromLeft (4); }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        const float x0 = xOf (inAt), x1 = xOf (outAt);
        dragging = std::abs (e.position.x - x0) <= std::abs (e.position.x - x1) ? 1 : 2;
        mouseDrag (e);
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragging == 0) return;
        const int64_t at = std::clamp (sampleAt (e.position.x), v0, v1);
        if (dragging == 1) inAt = std::min (at, outAt - 2); else outAt = std::max (at, inAt + 2);
        repaint();
    }
    void mouseUp (const juce::MouseEvent&) override
    {
        dragging = 0;
        // the joins inside may have changed
        joinCount = (int) deck.joinsIn (track, inAt, outAt).size();
        repaint();
    }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        const int64_t at = sampleAt (e.position.x);
        const double k = w.deltaY > 0 ? 0.8 : 1.25;
        v0 = at - (int64_t) ((double) (at - v0) * k); v1 = at + (int64_t) ((double) (v1 - at) * k);
        if (v1 - v0 < 64) v1 = v0 + 64;
        reread();
        repaint();
    }

private:
    TapeDeck& deck;
    TapeTrack& track;
    int64_t inAt, outAt, join = 0, v0 = 0, v1 = 1;
    int joinCount = 0, curve = 0, dragging = 0;
    juce::AudioFormatManager formats;
    struct Source { juce::File file; int64_t base = 0, start = 0, end = 0; };   // base: where the recording's first sample is on tape
    Source under, over;
    std::vector<std::pair<float, float>> underCols, overCols;
    juce::OwnedArray<juce::TextButton> curveB;
    juce::TextButton applyB { "Apply" }, listenB { "Apply and listen" }, closeB { "Close" };

    double rate() const { return std::max (1.0, deck.transport.sampleRate.load()); }
    juce::Rectangle<int> waveArea() const { return { 16, 82, getWidth() - 32, getHeight() - 82 - 72 }; }
    float xOf (int64_t p) const { const auto a = waveArea(); return (float) a.getX() + (float) a.getWidth() * (float) (p - v0) / (float) std::max<int64_t> (1, v1 - v0); }
    int64_t sampleAt (float x) const { const auto a = waveArea(); return v0 + (int64_t) ((double) (x - (float) a.getX()) / std::max (1, a.getWidth()) * (double) (v1 - v0)); }

    static Source peaksFor (const Take& t) { return { t.file, t.start - t.offset, t.start, t.end() }; }

    // min and max of each pixel column over the view, from the recording itself (all of it, used or spare)
    void reread()
    {
        const int w = std::max (1, waveArea().getWidth());
        for (auto [src, cols] : { std::pair { &under, &underCols }, std::pair { &over, &overCols } })
        {
            cols->assign ((size_t) w, { 0.0f, 0.0f });
            std::unique_ptr<juce::AudioFormatReader> rd (src->file.existsAsFile() ? formats.createReaderFor (src->file) : nullptr);
            if (rd == nullptr) continue;
            juce::AudioBuffer<float> buf (1, 4096);
            for (int c = 0; c < w; ++c)
            {
                const int64_t p0 = v0 + (v1 - v0) * c / w, p1 = std::max (p0 + 1, v0 + (v1 - v0) * (c + 1) / w);
                const int64_t f0 = std::max<int64_t> (0, p0 - src->base), f1 = std::min<int64_t> (rd->lengthInSamples, p1 - src->base);
                if (f1 <= f0) continue;
                const int n = (int) std::min<int64_t> (4096, f1 - f0);
                rd->read (&buf, 0, n, f0, true, false);
                auto mm = buf.findMinMax (0, 0, n);
                (*cols)[(size_t) c] = { mm.getStart(), mm.getEnd() };
            }
        }
    }

    void drawWave (juce::Graphics& g, juce::Rectangle<int> r, const std::vector<std::pair<float, float>>& cols, juce::Colour c)
    {
        const float mid = (float) r.getCentreY(), h = (float) r.getHeight() * 0.42f;
        for (size_t i = 0; i < cols.size(); ++i)
        {
            const auto [lo, hi] = cols[i];
            if (lo == 0.0f && hi == 0.0f) continue;
            g.setColour (c);
            g.drawVerticalLine (r.getX() + (int) i, mid - hi * h, mid - lo * h + 1.0f);
        }
    }

    static void styleKey (juce::TextButton& b)
    {
        b.setColour (juce::TextButton::buttonColourId, juce::Colour (0xffd9c9a3));
        b.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffb87333));
        b.setColour (juce::TextButton::textColourOffId, juce::Colour (0xff2a2520));
        b.setColour (juce::TextButton::textColourOnId, juce::Colours::white);
    }

    void apply (bool listen)
    {
        if (deck.isRecording()) return;
        const int made = deck.crossfadeRange (track, inAt, outAt, curve);
        if (onNote) onNote (made > 0 ? juce::String (made) + (made == 1 ? " crossfade made" : " crossfades made") + " (Ctrl Z takes it back)"
                                     : juce::String ("No join between two takes inside, or no recording to spare there"));
        if (made > 0 && listen && ! deck.isRolling())
        {
            deck.locate (std::max<int64_t> (0, inAt - (int64_t) (rate() * 2.0)));
            deck.play();
        }
        if (made > 0) close();
    }

    void close()
    {
        if (auto* w = findParentComponentOfClass<juce::DialogWindow>()) w->exitModalState (0);
    }
};
