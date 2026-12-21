#pragma once

// The loupe: a round magnifying glass that follows the mouse and shows what is under it larger. It redraws the
// controls at the larger size (not a blown-up picture), so small knobs and labels come out sharp. It floats in a
// window of its own that lets every click through to what is beneath, and works over any of the app's windows.
#include <juce_gui_basics/juce_gui_basics.h>

class Loupe final : public juce::Component, private juce::Timer
{
public:
    Loupe()
    {
        setInterceptsMouseClicks (false, false);
        setOpaque (false);
        setSize (kSize, kSize);
    }
    ~Loupe() override { setPower (0); }

    // 0 = off, else how much larger (2 or 3)
    void setPower (int p)
    {
        power = p;
        if (power > 0)
        {
            if (! isOnDesktop())
                addToDesktop (juce::ComponentPeer::windowIsTemporary | juce::ComponentPeer::windowIgnoresMouseClicks
                              | juce::ComponentPeer::windowIgnoresKeyPresses);
            setAlwaysOnTop (true);
            startTimerHz (30);
            timerCallback();
            setVisible (true);
        }
        else
        {
            stopTimer();
            setVisible (false);
            if (isOnDesktop()) removeFromDesktop();
        }
    }
    int getPower() const { return power; }

    static constexpr int kSize = 240;

    void paint (juce::Graphics& g) override
    {
        const auto b = getLocalBounds().toFloat().reduced (3);
        juce::Path circle; circle.addEllipse (b);
        g.saveState();
        g.reduceClipRegion (circle);
        g.fillAll (juce::Colour (0xff15171a));
        if (view.isValid()) g.drawImage (view, b, juce::RectanglePlacement::stretchToFit);
        g.restoreState();
        // the rim: gunmetal with a copper edge, and a fine cross at the centre
        g.setColour (juce::Colour (0xff23272c)); g.drawEllipse (b, 5.0f);
        g.setColour (juce::Colour (0xffb87333)); g.drawEllipse (b.reduced (2.5f), 1.5f);
        g.setColour (juce::Colour (0x66ffffff));
        const auto c = b.getCentre();
        g.drawLine (c.x - 6, c.y, c.x + 6, c.y, 1.0f);
        g.drawLine (c.x, c.y - 6, c.x, c.y + 6, 1.0f);
    }

private:
    int power = 0;
    juce::Image view;
    juce::Point<int> lastMouse { -1, -1 };

    void timerCallback() override
    {
        const auto mouse = juce::Desktop::getMousePosition();
        setCentrePosition (mouse);
        // the window under the mouse (not this one: it lets the mouse through)
        juce::Component* under = nullptr;
        auto& d = juce::Desktop::getInstance();
        for (int i = d.getNumComponents(); --i >= 0;)
        {
            auto* c = d.getComponent (i);
            if (c == this || c == nullptr || ! c->isVisible() || ! c->isShowing()) continue;
            if (c->getScreenBounds().contains (mouse)) { under = c; break; }
        }
        if (under == nullptr) { view = {}; repaint(); return; }
        const float scale = (float) power;
        const int span = juce::roundToInt ((float) kSize / scale);
        const auto local = under->getLocalPoint (nullptr, mouse);
        auto area = juce::Rectangle<int> (span, span).withCentre (local).getIntersection (under->getLocalBounds());
        if (area.isEmpty()) { view = {}; repaint(); return; }
        // drawn at the larger size, so it stays sharp; the part outside the window is left dark
        auto shot = under->createComponentSnapshot (area, true, scale * juce::Desktop::getInstance().getGlobalScaleFactor());
        view = juce::Image (juce::Image::ARGB, kSize, kSize, true);
        {
            juce::Graphics g (view);
            const auto full = juce::Rectangle<int> (span, span).withCentre (local);
            const float k = (float) kSize / (float) span;
            g.drawImage (shot, juce::Rectangle<float> ((float) (area.getX() - full.getX()) * k, (float) (area.getY() - full.getY()) * k,
                                                       (float) area.getWidth() * k, (float) area.getHeight() * k));
        }
        repaint();
    }
};
