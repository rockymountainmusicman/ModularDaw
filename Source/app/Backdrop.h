#pragma once

// The backdrop: a Modular DAW wall over each screen, behind the app's windows, so the desktop and other apps' clutter
// stay out of sight while you work. It never comes in front: a click on it brings the console forward again. It goes
// away when the app closes, or at once with "Show the desktop" (which also minimises the app until you bring it back).
#include <juce_gui_basics/juce_gui_basics.h>

class Backdrop final : public juce::Component
{
public:
    std::function<void()> onTouched;   // clicked or brought forward: put the app's windows back on top of it

    explicit Backdrop (juce::Rectangle<int> screen)
    {
        setOpaque (true);
        setBounds (screen);
        addToDesktop (0);   // no title bar, not on the taskbar
    }

    void paint (juce::Graphics& g) override
    {
        if (image.getWidth() != getWidth() || image.getHeight() != getHeight()) render();
        g.drawImageAt (image, 0, 0);
    }

    void mouseDown (const juce::MouseEvent&) override { if (onTouched) onTouched(); }
    void broughtToFront() override { if (onTouched) juce::MessageManager::callAsync ([sp = juce::Component::SafePointer<Backdrop> (this)] { if (sp != nullptr && sp->onTouched) sp->onTouched(); }); }

    static juce::File settingFile()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("uFx Audio/Modular DAW/backdrop.txt");
    }
    static bool enabled() { auto f = settingFile(); return ! f.existsAsFile() || f.loadFileAsString().trim() != "off"; }
    static void setEnabled (bool on) { settingFile().getParentDirectory().createDirectory(); settingFile().replaceWithText (on ? "on" : "off"); }

private:
    juce::Image image;

    // drawn once per size: a dark studio wall with faint module rails and the name
    void render()
    {
        const int w = std::max (1, getWidth()), h = std::max (1, getHeight());
        image = juce::Image (juce::Image::RGB, w, h, true);
        juce::Graphics g (image);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff1d2024), (float) w * 0.5f, (float) h * 0.35f,
                                                 juce::Colour (0xff0c0d0f), 0.0f, (float) h, true));
        g.fillAll();

        // module rails: thin vertical panels like a row of console modules, with screw holes top and bottom
        const int mod = 76;
        for (int x = mod / 2; x < w; x += mod)
        {
            g.setColour (juce::Colour (0x0affffff));
            g.drawVerticalLine (x, 0.0f, (float) h);
            g.setColour (juce::Colour (0x14000000));
            g.drawVerticalLine (x + 1, 0.0f, (float) h);
            g.setColour (juce::Colour (0x10ffffff));
            for (float y : { 18.0f, (float) h - 24.0f })
                g.drawEllipse ((float) x + mod * 0.5f - 3.0f, y, 6.0f, 6.0f, 1.0f);
        }
        // a horizontal rail across the middle third
        g.setColour (juce::Colour (0x08ffffff));
        g.fillRect (0, (int) (h * 0.62f), w, 2);

        // the name, large and quiet
        const float big = juce::jlimit (36.0f, 140.0f, (float) w / 14.0f);
        g.setFont (juce::FontOptions (big, juce::Font::bold));
        g.setColour (juce::Colour (0x16ffffff));
        auto r = juce::Rectangle<int> (0, (int) (h * 0.62f) - (int) (big * 1.35f), w, (int) (big * 1.2f));
        g.drawText ("MODULAR DAW", r, juce::Justification::centred, false);
        g.setFont (juce::FontOptions (big * 0.22f));
        g.setColour (juce::Colour (0x22ffffff));
        g.drawText ("by uFx Audio", r.translated (0, (int) (big * 1.0f)).withHeight ((int) (big * 0.4f)), juce::Justification::centred, false);
    }
};

// one backdrop per screen
class Backdrops
{
public:
    std::function<void()> onTouched;

    void show()
    {
        if (! walls.empty()) { for (auto& b : walls) b->setVisible (true); return; }
        for (auto& d : juce::Desktop::getInstance().getDisplays().displays)
        {
            walls.push_back (std::make_unique<Backdrop> (d.totalArea));
            walls.back()->onTouched = [this] { if (onTouched) onTouched(); };
            walls.back()->setVisible (true);
        }
    }
    void hide() { walls.clear(); }
    bool showing() const { return ! walls.empty(); }
    // behind the given window (a desktop window cannot simply be sent to the back)
    void sendBehind (juce::Component& front)
    {
        for (auto& b : walls)
        {
           #if JUCE_LINUX
            // JUCE's X11 restack puts the *other* window underneath, so ask it the other way round
            if (auto* p = front.getPeer()) if (auto* q = b->getPeer()) p->toBehind (q);
           #else
            b->toBehind (&front);
           #endif
        }
    }

private:
    std::vector<std::unique_ptr<Backdrop>> walls;
};
