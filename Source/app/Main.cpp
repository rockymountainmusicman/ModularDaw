// Modular DAW by uFx Audio: standalone app (phase 1 shell).
#include "MainComponent.h"
#include "CrashLog.h"
#include "Backdrop.h"

class ModularDawApp final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override    { return "Modular DAW"; }
    const juce::String getApplicationVersion() override { return MDAW_VERSION; }
    bool moreThanOneInstanceAllowed() override          { return false; }

    void initialise (const juce::String&) override
    {
        crashlog::install();
        const auto last = crashlog::takeLastReport();
        window = std::make_unique<Window>();
        if (last.isNotEmpty())
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Last session crashed",
                last + "\nThe full report is crash-previous.txt in " + crashlog::folder().getFullPathName() + ".");
    }
    void shutdown() override { window.reset(); }
    void systemRequestedQuit() override { quit(); }

private:
    struct Window final : juce::DocumentWindow
    {
        Window() : DocumentWindow ("Modular DAW by uFx Audio", juce::Colour (0xff1b1d20), allButtons)
        {
            setUsingNativeTitleBar (true);
            auto* main = new MainComponent();
            main->onShowDesktop = [this] { showDesktop(); };
            main->onBackdrop = [this] (bool on) { Backdrop::setEnabled (on); if (on) showBackdrop(); else backdrops.hide(); };
            main->backdropOn = [] { return Backdrop::enabled(); };
            setContentOwned (main, true);
            setResizable (true, true);
            setResizeLimits (900, 560, 4000, 3000);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
            setFullScreen (true);   // with the native title bar this maximises the window: a console wants the whole screen
            backdrops.onTouched = [this] { if (isMinimised()) restore(); else { backdrops.sendBehind (*this); toFront (true); } };
            backdrops.onRestore = [this] { restore(); };
            backdrops.onShowDesktop = [this] { showDesktop(); };
            if (Backdrop::enabled()) juce::MessageManager::callAsync ([this] { showBackdrop(); });
        }
        ~Window() override { backdrops.hide(); }
        void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }

        Backdrops backdrops;
        std::vector<juce::Component::SafePointer<juce::Component>> hidden;   // the app's other windows, while the desktop shows

        void restore()
        {
            backdrops.setPrompt (false);
            setMinimised (false);
            setVisible (true);
            backdrops.sendBehind (*this);
            toFront (true);
        }

        void showBackdrop()
        {
            backdrops.show();
            backdrops.sendBehind (*this);
            toFront (true);
        }

        // the emergency exit: everything of the app out of the way until its window is brought back
        void showDesktop()
        {
            backdrops.setPrompt (false);
            backdrops.hide();
            hidden.clear();
            auto& d = juce::Desktop::getInstance();
            for (int i = 0; i < d.getNumComponents(); ++i)
                if (auto* c = d.getComponent (i); c != nullptr && c != this && c->isVisible()) hidden.push_back (c);
            for (auto& c : hidden) c->setVisible (false);
            setMinimised (true);
        }

        void minimisationStateChanged (bool minimised) override
        {
            // minimised with the wall up (the title bar's button, Windows key + M): the wall offers the way back
            if (minimised) { if (backdrops.showing()) backdrops.setPrompt (true); return; }
            backdrops.setPrompt (false);
            for (auto& c : hidden) if (c != nullptr) c->setVisible (true);
            hidden.clear();
            if (Backdrop::enabled()) showBackdrop();
        }
    };
    std::unique_ptr<Window> window;
};

START_JUCE_APPLICATION (ModularDawApp)
