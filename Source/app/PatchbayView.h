#pragma once

// The patchbay on screen: a row of jack pairs (top = source, bottom = destination) and the mults. Drag from a top jack or
// a mult jack to a bottom jack or a mult jack to patch; right-click a jack to pull its cords. A live normal is drawn as a
// short link between the pair's jacks.
#include <juce_gui_basics/juce_gui_basics.h>
#include "Console.h"

class PatchbayView final : public juce::Component
{
public:
    std::function<void()> onChange;

    explicit PatchbayView (Console& c) : console (c) {}

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff15171a));
        auto& bay = console.bay;
        g.setFont (11.0f);

        for (int i : console.displayPairs())
        {
            const auto t = jackPos ({ mdaw::Jack::top, i }), b = jackPos ({ mdaw::Jack::bottom, i });
            if (bay.normalActive (i)) { g.setColour (juce::Colour (0xff4f5660)); g.drawLine (t.x, t.y + kR, b.x, b.y - kR, 2.0f); }
            drawJack (g, t); drawJack (g, b);
            g.setColour (juce::Colour (0xffb8bec6));
            g.drawFittedText (bay.pair (i).label, juce::Rectangle<int> ((int) t.x - 18, 6, 36, 28), juce::Justification::centred, 2);
            g.setColour (normalColour (bay.pair (i).normal));
            g.fillRect (juce::Rectangle<float> (t.x - 8, b.y + kR + 6, 16, 3));
        }
        for (int m = 0; m < console.mults; ++m)
        {
            const auto p = jackPos ({ mdaw::Jack::mult, m });
            g.setColour (juce::Colour (0xff2a2e33));
            g.fillRoundedRectangle (p.x - 15, p.y - 40, 30, 80, 6);
            drawJack (g, { p.x, p.y - 20 }); drawJack (g, { p.x, p.y + 20 });
            g.setColour (juce::Colour (0xffb8bec6));
            g.drawFittedText ("Mult " + juce::String (m + 1), juce::Rectangle<int> ((int) p.x - 20, 6, 40, 28), juce::Justification::centred, 2);
        }

        const juce::Colour cordColours[] = { juce::Colour (0xffe0573f), juce::Colour (0xff3f8fe0), juce::Colour (0xffe0b13f), juce::Colour (0xff4fc27a), juce::Colour (0xffb06ad8) };
        int k = 0;
        for (auto& c : bay.cords()) drawCord (g, jackPos (c.from, true), jackPos (c.to, false), cordColours[(k++) % 5]);
        if (dragging) drawCord (g, jackPos (dragFrom, true), dragPoint, juce::Colours::white.withAlpha (0.7f));

        g.setColour (juce::Colour (0xff8a9099));
        g.drawText ("Drag top or mult jack to bottom or mult jack to patch. Right-click a jack to pull its cords.  "
                    "Grey = normalled, amber = half-normal, dark = open.",
                    getLocalBounds().removeFromBottom (20).reduced (8, 0).withWidth (900), juce::Justification::centredLeft);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        auto j = hit (e.position);
        if (! j) return;
        if (e.mods.isPopupMenu()) { console.bay.clearJack (*j); changed(); return; }
        if (j->kind == mdaw::Jack::bottom) return;
        dragFrom = *j; dragging = true; dragPoint = e.position; repaint();
    }

    void mouseDrag (const juce::MouseEvent& e) override { if (dragging) { dragPoint = e.position; repaint(); } }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! dragging) return;
        dragging = false;
        if (auto j = hit (e.position); j && j->kind != mdaw::Jack::top && ! (*j == dragFrom))
            if (! console.bay.patch ({ dragFrom, *j }))
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Patchbay",
                                                        "That cord would feed a signal back into itself, so it was not patched.");
        changed();
    }

private:
    Console& console;
    static constexpr float kR = 7.0f;
    bool dragging = false;
    mdaw::Jack dragFrom;
    juce::Point<float> dragPoint;

    void changed() { repaint(); if (onChange) onChange(); }

public:
    static constexpr float kPitch = 40.0f;

    // the width the bay needs for the console as it stands
    int idealWidth() const { return (int) (10.0f + kPitch * (float) console.displayPairs().size() + 40.0f + 50.0f * (float) console.mults + 20.0f); }

private:
    int slotOf (int pairIndex) const
    {
        const auto d = console.displayPairs();
        auto it = std::find (d.begin(), d.end(), pairIndex);
        return it == d.end() ? -1 : (int) (it - d.begin());
    }

    juce::Point<float> jackPos (mdaw::Jack j, bool asSource = true) const
    {
        if (j.kind == mdaw::Jack::mult)
        {
            const float x = 10.0f + kPitch * (float) console.displayPairs().size() + 40.0f + 50.0f * (float) j.index, y = 80.0f;
            return { x, y + (asSource ? 20.0f : -20.0f) };
        }
        const float x = 10.0f + kPitch * ((float) slotOf (j.index) + 0.5f);
        return { x, j.kind == mdaw::Jack::top ? 56.0f : 104.0f };
    }

    std::optional<mdaw::Jack> hit (juce::Point<float> p) const
    {
        for (int i : console.displayPairs())
            for (auto kind : { mdaw::Jack::top, mdaw::Jack::bottom })
                if (jackPos ({ kind, i }).getDistanceFrom (p) <= kR + 3) return mdaw::Jack { kind, i };
        for (int m = 0; m < console.mults; ++m)
        {
            const auto c = jackPos ({ mdaw::Jack::mult, m });
            if (std::abs (p.x - c.x) <= 15 && std::abs (p.y - (c.y - 20)) <= 40) return mdaw::Jack { mdaw::Jack::mult, m };
        }
        return std::nullopt;
    }

    static juce::Colour normalColour (mdaw::Normal n)
    {
        return n == mdaw::Normal::normalled ? juce::Colour (0xff8a9099) : n == mdaw::Normal::halfNormal ? juce::Colour (0xffe0b13f) : juce::Colour (0xff34383e);
    }

    void drawJack (juce::Graphics& g, juce::Point<float> p) const
    {
        g.setColour (juce::Colour (0xff3a3f46)); g.fillEllipse (p.x - kR, p.y - kR, 2 * kR, 2 * kR);
        g.setColour (juce::Colour (0xff0b0c0d)); g.fillEllipse (p.x - 3, p.y - 3, 6, 6);
    }

    static void drawCord (juce::Graphics& g, juce::Point<float> a, juce::Point<float> b, juce::Colour c)
    {
        juce::Path p; p.startNewSubPath (a);
        const float sag = std::min (50.0f, 20.0f + 0.1f * a.getDistanceFrom (b));
        p.cubicTo (a.x, a.y + sag, b.x, b.y + sag, b.x, b.y);
        g.setColour (c.withAlpha (0.85f)); g.strokePath (p, juce::PathStrokeType (3.0f));
    }
};
