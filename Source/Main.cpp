#include <JuceHeader.h>
#include "MainComponent.h"

//==============================================================================
// Application + window. You shouldn't need to edit this file.
//==============================================================================
class FPSApplication : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override    { return "First Person Shooter"; }
    const juce::String getApplicationVersion() override { return "0.2"; }
    bool moreThanOneInstanceAllowed() override          { return true; }

    void initialise (const juce::String&) override      { mainWindow = std::make_unique<MainWindow> (getApplicationName()); }
    void shutdown() override                            { mainWindow = nullptr; }
    void systemRequestedQuit() override                 { quit(); }

    class MainWindow : public juce::DocumentWindow
    {
    public:
        explicit MainWindow (juce::String name)
            : DocumentWindow (name,
                              juce::Desktop::getInstance().getDefaultLookAndFeel().findColour (ResizableWindow::backgroundColourId),
                              DocumentWindow::allButtons)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (new MainComponent(), true);
            setResizable (true, true);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
        }

        void closeButtonPressed() override { JUCEApplication::getInstance()->systemRequestedQuit(); }
    };

private:
    std::unique_ptr<MainWindow> mainWindow;
};

START_JUCE_APPLICATION (FPSApplication)
