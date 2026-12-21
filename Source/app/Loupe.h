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

    // The app's window that is really on top under the mouse. The desktop list is not in stacking order, so the full
    // screen wall behind everything used to win, and the lens showed only its dark paint. On Windows the stacking
    // order comes from the system; elsewhere the smallest window under the mouse wins (walls cover the whole screen).
    juce::Component* windowUnder (juce::Point<int> mouse)
    {
        auto& d = juce::Desktop::getInstance();
        auto usable = [&] (juce::Component* c)
        {
            return c != nullptr && c != this && c->isVisible() && c->isShowing() && (c->getPeer() == nullptr || ! c->getPeer()->isMinimised())
                && c->getScreenBounds().contains (mouse);
        };
       #if JUCE_WINDOWS
        using GetTop = void* (__stdcall*) (void*);
        using GetNext = void* (__stdcall*) (void*, unsigned int);
        static juce::DynamicLibrary user32 ("user32.dll");
        static auto getTop = (GetTop) user32.getFunction ("GetTopWindow");
        static auto getNext = (GetNext) user32.getFunction ("GetWindow");
        if (getTop != nullptr && getNext != nullptr)
        {
            for (auto* h = getTop (nullptr); h != nullptr; h = getNext (h, 2 /* GW_HWNDNEXT */))
                for (int i = 0; i < d.getNumComponents(); ++i)
                    if (auto* c = d.getComponent (i); c != nullptr && c->getPeer() != nullptr
                                                      && c->getPeer()->getNativeHandle() == h && usable (c))
                        return c;
        }
       #endif
        juce::Component* best = nullptr;
        for (int i = d.getNumComponents(); --i >= 0;)
            if (auto* c = d.getComponent (i); usable (c))
                if (best == nullptr || c->getWidth() * c->getHeight() < best->getWidth() * best->getHeight())
                    best = c;
        return best;
    }

    void timerCallback() override
    {
        const auto mouse = juce::Desktop::getMousePosition();
        setCentrePosition (mouse);
        auto* under = windowUnder (mouse);
        if (under == nullptr) { view = {}; repaint(); return; }
        const float scale = (float) power;
        const int span = juce::roundToInt ((float) kSize / scale);
        const auto local = under->getLocalPoint (nullptr, mouse);
        auto area = juce::Rectangle<int> (span, span).withCentre (local).getIntersection (under->getLocalBounds());
        if (area.isEmpty()) { view = {}; repaint(); return; }
        // drawn at the larger size, so it stays sharp; the part outside the window is left dark
        // drawn into software images: on Windows, JUCE 8 draws with Direct2D, and its own snapshot images came out
        // black in the lens there. Painting the window ourselves into a plain image avoids that.
        const float k = (float) kSize / (float) span;
        const auto full = juce::Rectangle<int> (span, span).withCentre (local);
        view = juce::Image (juce::Image::ARGB, kSize, kSize, true, juce::SoftwareImageType());
        {
            juce::Graphics g (view);
            g.addTransform (juce::AffineTransform::translation ((float) -full.getX(), (float) -full.getY()).scaled (k));
            g.reduceClipRegion (area);
            under->paintEntireComponent (g, true);
        }
        repaint();
    }
};
