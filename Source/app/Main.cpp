// Modular DAW by Umberfield Audio: standalone app (phase 1 shell).
#include "MainComponent.h"
#include "CrashLog.h"
#include "Backdrop.h"
#include "Splash.h"

class ModularDawApp final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override    { return edition::name(); }
    const juce::String getApplicationVersion() override { return MDAW_VERSION; }
    // a linked desk (Desks > New linked app desk) is a second copy of the app on purpose
    bool moreThanOneInstanceAllowed() override          { return linkDeskSlot() >= 0; }
    static int linkDeskSlot()
    {
        const auto args = juce::StringArray::fromTokens (juce::JUCEApplicationBase::getCommandLineParameters(), true);
        const int i = args.indexOf ("--link-desk");
        return i >= 0 && i + 1 < args.size() ? args[i + 1].getIntValue() : -1;
    }
    static int linkDeskModel()
    {
        const auto args = juce::StringArray::fromTokens (juce::JUCEApplicationBase::getCommandLineParameters(), true);
        const int i = args.indexOf ("--model");
        return i >= 0 && i + 1 < args.size() ? args[i + 1].getIntValue() : 0;
    }

    void initialise (const juce::String& commandLine) override
    {
        crashlog::install();
        if (linkDeskSlot() >= 0)   // a linked desk: no splash, no crash report of the host's, straight to its console
        {
            window = std::make_unique<Window> (linkDeskSlot(), linkDeskModel());
            const auto args = juce::StringArray::fromTokens (commandLine, true);
            const int i = args.indexOf ("--desk-session");   // a linked project reopening: this desk's own session
            if (i >= 0 && i + 1 < args.size())
            {
                const juce::File f (args[i + 1].unquoted());
                juce::MessageManager::callAsync ([this, f]
                {
                    if (window != nullptr)
                        if (auto* main = dynamic_cast<MainComponent*> (window->getContentComponent())) main->openDeskSession (f);
                });
            }
            return;
        }
        // the splash first, drawn on the screen before anything else, so the logo is there from the first moment;
        // the console (which opens the audio interface and can take seconds) is built once the splash is showing
        splash = std::make_unique<Splash>();
        splash->onGone = [this] { splash.reset(); if (window != nullptr) window->showConsole(); };
        splash->drawNow();
        juce::Timer::callAfterDelay (120, [this, commandLine]
        {
            const auto last = crashlog::takeLastReport();
            window = std::make_unique<Window> (-1, 0, splash != nullptr);   // the console waits behind the splash, built
            if (splash != nullptr) { splash->toFront (false); splash->ready(); } else window->showConsole();
            if (last.isNotEmpty())
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Last session crashed",
                    last + "\nThe full report is crash-previous.txt in " + crashlog::folder().getFullPathName() + ".");
            openFromCommandLine (commandLine);
        });
    }
    // a session double-clicked while the app is already open comes here (only one copy of the app runs)
    void anotherInstanceStarted (const juce::String& commandLine) override
    {
        if (window != nullptr) { if (splash != nullptr) splash->close(); window->showConsole(); if (window->isMinimised()) window->setMinimised (false); window->toFront (true); }
        openFromCommandLine (commandLine);
    }
    void openFromCommandLine (const juce::String& commandLine)
    {
        const auto path = commandLine.trim().unquoted();
        if (! path.endsWithIgnoreCase (".mdaw") && ! path.endsWithIgnoreCase (".mdawpack")) return;
        const juce::File f (path);
        juce::MessageManager::callAsync ([this, f]
        {
            if (window != nullptr)
                if (auto* main = dynamic_cast<MainComponent*> (window->getContentComponent())) main->openSessionFile (f);
        });
    }
    void shutdown() override { splash.reset(); window.reset(); }
    void systemRequestedQuit() override { quit(); }

private:
    struct Window final : juce::DocumentWindow
    {
        void visibilityChanged() override { juce::DocumentWindow::visibilityChanged(); darkTitleBar (*this); }
        explicit Window (int linkSlot = -1, int model = 0, bool waitForSplash = false)
            : DocumentWindow (linkSlot >= 0 ? edition::title() + " - Linked desk " + juce::String (linkSlot + 1) + ": " + MainComponent::modelName (model) + " (linked app)"
                                            : juce::String (edition::name()) + " " MDAW_VERSION " by Umberfield Audio", juce::Colour (0xff1b1d20), allButtons)
        {
            setUsingNativeTitleBar (true);
            auto* main = new MainComponent (nullptr, linkSlot);
            if (linkSlot >= 0) main->setDeskModel (model);
            main->onShowDesktop = [this] { showDesktop(); };
            main->onBackdrop = [this] (bool on) { Backdrop::setEnabled (on); if (on) showBackdrop(); else backdrops.hide(); };
            main->backdropOn = [] { return Backdrop::enabled(); };
            setContentOwned (main, true);
            setResizable (true, true);
            setResizeLimits (900, 560, 4000, 3000);
            centreWithSize (getWidth(), getHeight());
            if (! waitForSplash) showConsole();   // otherwise it shows when the splash goes (Main::initialise)
            backdrops.onTouched = [this] { if (isMinimised()) restore(); else { backdrops.sendBehind (*this); toFront (true); } };
            backdrops.onRestore = [this] { restore(); };
            backdrops.onShowDesktop = [this] { showDesktop(); };
            watch.check = [this] { watchWindows(); };
            watch.startTimer (250);
        }
        void showConsole()
        {
            if (isVisible()) return;
            setVisible (true);
            setFullScreen (true);   // with the native title bar this maximises the window: a console wants the whole screen
            darkTitleBar (*this);
            toFront (true);
            if (Backdrop::enabled()) juce::MessageManager::callAsync ([this] { showBackdrop(); });
        }
        ~Window() override { watch.stopTimer(); backdrops.hide(); }
        void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }

        Backdrops backdrops;
        struct Watch final : juce::Timer { std::function<void()> check; void timerCallback() override { if (check) check(); } } watch;
        std::vector<juce::Component::SafePointer<juce::Component>> hidden;   // the app's other windows, while the desktop shows

        // the app's windows other than the walls: the console, a detached Reel or Rack, piano rolls, plugin windows
        std::vector<juce::Component*> appWindows()
        {
            std::vector<juce::Component*> v;
            auto& d = juce::Desktop::getInstance();
            for (int i = 0; i < d.getNumComponents(); ++i)
                if (auto* c = d.getComponent (i); c != nullptr && ! backdrops.isWall (c) && dynamic_cast<juce::TopLevelWindow*> (c) != nullptr
                                                  && dynamic_cast<juce::TooltipWindow*> (c) == nullptr)
                    v.push_back (c);
            return v;
        }

        static bool minimised (juce::Component* c) { auto* p = c->getPeer(); return p != nullptr && p->isMinimised(); }

        // brings back every window of the app that was minimised, the console in front
        void restore()
        {
            backdrops.setPrompt (false);
            for (auto* c : appWindows())
                if (c != this && c->isVisible() && minimised (c))
                    if (auto* p = c->getPeer()) p->setMinimised (false);
            setMinimised (false);
            setVisible (true);
            for (auto* c : appWindows()) if (c != this && c->isVisible()) backdrops.sendBehind (*c);
            backdrops.sendBehind (*this);
            toFront (true);
        }

        // with the wall up, once the last of the app's windows is minimised (whichever module it is), the wall asks
        // whether to bring the app back or show the desktop
        void watchWindows()
        {
            if (! backdrops.showing() || ! hidden.empty()) return;   // Show desktop put them away on purpose
            bool open = false;
            for (auto* c : appWindows()) if (c->isVisible() && ! minimised (c)) { open = true; break; }
            if (! open && ! backdrops.prompting()) backdrops.setPrompt (true);
            else if (open && backdrops.prompting()) backdrops.setPrompt (false);   // one was brought back from the taskbar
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
            // minimised with the wall up (the title bar's button, Windows key + M): if it was the last window open, the
            // wall offers the way back
            if (minimised) { watchWindows(); return; }
            backdrops.setPrompt (false);
            for (auto& c : hidden) if (c != nullptr) c->setVisible (true);
            hidden.clear();
            if (Backdrop::enabled()) showBackdrop();
        }
    };
    std::unique_ptr<Window> window;
    std::unique_ptr<Splash> splash;
};

START_JUCE_APPLICATION (ModularDawApp)
