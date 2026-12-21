#pragma once

// The loupe: a round magnifying glass that follows the mouse and shows what is under it larger. It redraws the
// controls at the larger size (not a blown-up picture), so small knobs and labels come out sharp. It lives inside
// the app window under the mouse (the main window or a module's own window) as its top child, lets every click
// through, and paints that window's components straight into the lens, the same way the window paints itself.
// (It used to float in a window of its own and copy the picture underneath; on Windows that came out blank.)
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
        if (power > 0) { startTimerHz (40); timerCallback(); }
        else
        {
            stopTimer();
            setVisible (false);
            if (auto* parent = getParentComponent()) parent->removeChildComponent (this);
        }
    }
    int getPower() const { return power; }

    static constexpr int kSize = 240;

    void paint (juce::Graphics& g) override
    {
        auto* host = getParentComponent();
        if (painting || host == nullptr) return;   // the host's paint below reaches the lens too: it stays out of its own view
        const juce::ScopedValueSetter<bool> busy (painting, true);
        const auto b = getLocalBounds().toFloat().reduced (3);
        juce::Path circle; circle.addEllipse (b);
        {
            juce::Graphics::ScopedSaveState keep (g);
            g.reduceClipRegion (circle);
            g.fillAll (juce::Colour (0xff15171a));
            // host point p shows at (p - centre) * power + the lens centre
            const auto c = getBounds().getCentre().toFloat();
            g.addTransform (juce::AffineTransform::translation (-c.x, -c.y).scaled ((float) power)
                                .translated ((float) getWidth() * 0.5f, (float) getHeight() * 0.5f));
            host->paintEntireComponent (g, true);
        }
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
    bool painting = false;
    juce::Point<int> lastMouse { -1, -1 };

    // The app's window that is really on top under the mouse. The desktop list is not in stacking order, so the full
    // screen wall behind everything could win. On Windows the stacking order comes from the system; elsewhere the
    // smallest window under the mouse wins (walls cover the whole screen).
    juce::Component* windowUnder (juce::Point<int> mouse)
    {
        auto& d = juce::Desktop::getInstance();
        auto usable = [&] (juce::Component* c)
        {
            return c != nullptr && c->isVisible() && c->isShowing() && (c->getPeer() == nullptr || ! c->getPeer()->isMinimised())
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

    // a window's own content, so the lens sits among the app's components (not over the title bar)
    static juce::Component* hostOf (juce::Component* window)
    {
        if (auto* rw = dynamic_cast<juce::ResizableWindow*> (window))
            if (auto* content = rw->getContentComponent()) return content;
        return window;
    }

    void timerCallback() override
    {
        const auto mouse = juce::Desktop::getMousePosition();
        auto* window = windowUnder (mouse);
        auto* host = window != nullptr ? hostOf (window) : nullptr;
        // only the app's working windows: not popup menus, tooltips or the wall behind
        if (host != nullptr && (host->getWidth() < 120 || host->getHeight() < 120 || dynamic_cast<juce::TooltipWindow*> (host) != nullptr))
            host = nullptr;
        if (host == nullptr || ! host->getScreenBounds().contains (mouse))
        {
            setVisible (false);
            return;
        }
        if (getParentComponent() != host) host->addChildComponent (this);
        const auto local = host->getLocalPoint (nullptr, mouse);
        if (local != lastMouse || ! isVisible())
        {
            lastMouse = local;
            setCentrePosition (local);
        }
        setVisible (true);
        if (host->getNumChildComponents() > 0 && host->getChildComponent (host->getNumChildComponents() - 1) != this) toFront (false);
        repaint();   // what is under it changes too (meters, the playhead)
    }
};
