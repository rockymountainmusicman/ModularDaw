#pragma once

// The backdrop: a Modular DAW wall over each screen, behind the app's windows, so the desktop and other apps' clutter
// stay out of sight while you work. It never comes in front: a click on it brings the console forward again. It goes
// away when the app closes, or at once with "Show the desktop" (which also minimises the app until you bring it back).
// When the app's windows are all minimised the wall shows a panel to bring them back or step out to the desktop, and
// a click anywhere on it brings them back too, so the wall can never leave you stuck (it covers the taskbar).
#include <juce_gui_basics/juce_gui_basics.h>
#include "Edition.h"

class Backdrop final : public juce::Component
{
public:
    std::function<void()> onTouched;   // clicked or brought forward: put the app's windows back on top of it
    std::function<void()> onRestore, onShowDesktop;   // the panel's buttons, while the app is minimised

    explicit Backdrop (juce::Rectangle<int> screen)
    {
        setOpaque (true);
        setBounds (screen);
        setWantsKeyboardFocus (true);
        restoreB.setButtonText (juce::String ("Bring ") + edition::name() + " back");
        restoreB.onClick = [this] { if (onRestore) onRestore(); };
        desktopB.setButtonText ("Show the desktop");
        desktopB.onClick = [this] { if (onShowDesktop) onShowDesktop(); };
        for (auto* b : { &restoreB, &desktopB })
        {
            b->setColour (juce::TextButton::buttonColourId, juce::Colour (0xff2a2e33));
            b->setColour (juce::TextButton::textColourOffId, juce::Colour (0xffe8ebef));
            addChildComponent (*b);
        }
        addToDesktop (0);   // no title bar, not on the taskbar
    }

    // the app's windows are minimised: show the way back
    void setPrompt (bool on)
    {
        prompt = on;
        restoreB.setVisible (on); desktopB.setVisible (on);
        resized();
        repaint();
    }

    void resized() override
    {
        auto r = panel();
        r = r.withTrimmedTop (r.getHeight() - 56).reduced (20, 10);
        restoreB.setBounds (r.removeFromLeft (r.getWidth() / 2).reduced (6, 0));
        desktopB.setBounds (r.reduced (6, 0));
    }

    bool keyPressed (const juce::KeyPress& k) override
    {
        if (! prompt) return false;
        if (k == juce::KeyPress::escapeKey) { if (onShowDesktop) onShowDesktop(); return true; }
        if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey) { if (onRestore) onRestore(); return true; }
        return false;
    }

    void paint (juce::Graphics& g) override
    {
        if (image.getWidth() != getWidth() || image.getHeight() != getHeight()) render();
        g.drawImageAt (image, 0, 0);
        if (prompt)
        {
            auto r = panel().toFloat();
            g.setColour (juce::Colour (0xee17191c)); g.fillRoundedRectangle (r, 10.0f);
            g.setColour (juce::Colour (0xff3a7bd5)); g.drawRoundedRectangle (r, 10.0f, 1.5f);
            g.setColour (juce::Colour (0xffe8ebef));
            g.setFont (juce::FontOptions (17.0f, juce::Font::bold));
            g.drawText (juce::String (edition::name()) + " is minimised", r.withHeight (44).translated (0, 14), juce::Justification::centred);
            g.setColour (juce::Colour (0xff8e959d));
            g.setFont (juce::FontOptions (12.5f));
            g.drawText ("Click anywhere or press Enter to bring it back, Esc for the desktop", r.withHeight (20).translated (0, 52), juce::Justification::centred);
        }
    }

    void mouseDown (const juce::MouseEvent&) override { if (prompt) { if (onRestore) onRestore(); return; } if (onTouched) onTouched(); }
    void broughtToFront() override { if (prompt) return; if (onTouched) juce::MessageManager::callAsync ([sp = juce::Component::SafePointer<Backdrop> (this)] { if (sp != nullptr && sp->onTouched) sp->onTouched(); }); }

    static juce::File settingFile()
    {
        return edition::dataFolder().getChildFile ("backdrop.txt");
    }
    static bool enabled() { auto f = settingFile(); return ! f.existsAsFile() || f.loadFileAsString().trim() != "off"; }
    static void setEnabled (bool on) { settingFile().getParentDirectory().createDirectory(); settingFile().replaceWithText (on ? "on" : "off"); }

private:
    juce::Image image;
    juce::TextButton restoreB, desktopB;
    bool prompt = false;

    juce::Rectangle<int> panel() const { return juce::Rectangle<int> (std::min (520, getWidth() - 40), 140).withCentre ({ getWidth() / 2, (int) (getHeight() * 0.3f) }); }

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
        g.drawText ("by Umberfield Audio", r.translated (0, (int) (big * 1.0f)).withHeight ((int) (big * 0.4f)), juce::Justification::centred, false);
    }
};

// one backdrop per screen
class Backdrops
{
public:
    std::function<void()> onTouched, onRestore, onShowDesktop;

    void show()
    {
        if (! walls.empty()) { for (auto& b : walls) b->setVisible (true); return; }
        for (auto& d : juce::Desktop::getInstance().getDisplays().displays)
        {
            walls.push_back (std::make_unique<Backdrop> (d.totalArea));
            walls.back()->onTouched = [this] { if (onTouched) onTouched(); };
            walls.back()->onRestore = [this] { if (onRestore) onRestore(); };
            walls.back()->onShowDesktop = [this] { if (onShowDesktop) onShowDesktop(); };
            walls.back()->setVisible (true);
            walls.back()->setPrompt (prompt);
        }
    }
    void setPrompt (bool on)
    {
        prompt = on;
        for (auto& b : walls) b->setPrompt (on);
        if (on && ! walls.empty()) { walls.front()->toFront (true); walls.front()->grabKeyboardFocus(); }
    }
    void hide() { walls.clear(); }
    bool showing() const { return ! walls.empty(); }
    bool prompting() const { return prompt; }
    bool isWall (const juce::Component* c) const
    {
        return std::any_of (walls.begin(), walls.end(), [c] (auto& b) { return b.get() == c; });
    }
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
    bool prompt = false;
};
