// Modular DAW by uFx Audio: standalone app (phase 1 shell).
#include "MainComponent.h"

class ModularDawApp final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override    { return "Modular DAW"; }
    const juce::String getApplicationVersion() override { return MDAW_VERSION; }
    bool moreThanOneInstanceAllowed() override          { return false; }

    void initialise (const juce::String&) override { window = std::make_unique<Window>(); }
    void shutdown() override { window.reset(); }
    void systemRequestedQuit() override { quit(); }

private:
    struct Window final : juce::DocumentWindow
    {
        Window() : DocumentWindow ("Modular DAW by uFx Audio", juce::Colour (0xff1b1d20), allButtons)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (new MainComponent(), true);
            setResizable (true, true);
            setResizeLimits (900, 560, 4000, 3000);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
            setFullScreen (true);   // with the native title bar this maximises the window: a console wants the whole screen
        }
        void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }
    };
    std::unique_ptr<Window> window;
};

START_JUCE_APPLICATION (ModularDawApp)
