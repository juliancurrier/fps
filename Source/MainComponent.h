#pragma once

#include <JuceHeader.h>

//==============================================================================
// FIRST PERSON SHOOTER (FPS) - v0.2   "Import Audio" mode, built to the mockup
//
//   OPTIONS screen  ->  PLAYER screen  ->  REVEAL screen
//
// PLAYER : pick 2-6 audio files. They are anonymised as Source A, B, C...
//          Step through them with Prev / Next (they all stay in sync, so every
//          switch lands on the same moment of the song), write notes, and answer
//          "better or worse than the last one?". Press BIG REVEAL when done.
// REVEAL : each real file name is shown above that source's own notes + answer.
//
// INPUT MONITOR (live inputs) is the next feature: the button is a placeholder.
//==============================================================================
class MainComponent : public juce::AudioAppComponent,
                      private juce::Timer
{
public:
    MainComponent();
    ~MainComponent() override;

    // Audio callbacks (these run on the AUDIO THREAD - keep them lean)
    void prepareToPlay (int samplesPerBlockExpected, double sampleRate) override;
    void getNextAudioBlock (const juce::AudioSourceChannelInfo& info) override;
    void releaseResources() override;

    // GUI callbacks
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;      // ~30x per second: moves the seek bar, handles repeat / end of song

    enum class Screen { options, player, reveal };

    //==========================================================================
    // One "Source" = one audio file being compared (one mix, one mic, etc.)
    struct Source
    {
        juce::File file;                         // the REAL identity (hidden until Reveal)
        juce::String label;                      // the BLIND identity: "A", "B", "C"...
        std::unique_ptr<juce::AudioFormatReaderSource> readerSource;
        juce::AudioTransportSource transport;    // declared AFTER readerSource so it is destroyed first
        float gain = 0.0f;                       // current fade level (audio thread only)
        juce::String notes;                      // the user's notes for this source
        int verdict = 0;                         // +1 better than the last one, -1 worse, 0 = no answer
        juce::String comparedToLabel;            // which source the verdict was measured against
    };

    static constexpr int maxSources = 6;

    // Actions
    void setScreen (Screen newScreen);
    void openChooser();
    void loadFiles (const juce::Array<juce::File>& files);
    void selectSource (int index);
    void commitNotes();                 // copies what's typed in the notepad into the current source
    void stepSource (int delta);
    void reshuffleOrder();
    void togglePlay();
    void pausePlayback();
    void seekAll (double seconds);
    void showReveal();
    void backToOptions();
    void refreshTrackLabel();
    void refreshVerdictButtons();
    void setVerdict (int verdict);
    int  positionInOrder (int sourceIndex) const;

    static juce::String formatTime (double seconds);

    // Audio data
    juce::TimeSliceThread readAheadThread { "FPS file read-ahead" };   // declared BEFORE sources
    juce::AudioFormatManager formatManager;
    std::vector<std::unique_ptr<Source>> sources;   // index = blind label (0 = "A")
    std::vector<int> order;                         // the order Prev / Next step through them
    juce::CriticalSection sourceLock;
    std::atomic<int> activeIndex { -1 };            // which source is audible (-1 = none)
    juce::AudioBuffer<float> tempBuffer;
    double currentSampleRate = 44100.0;
    int currentBlockSize = 512;
    double songLength = 0.0;                        // seconds (the shortest of the loaded files)

    // State
    Screen currentScreen = Screen::options;
    int selectedIndex = -1;                         // source being heard now
    int previousIndex = -1;                         // the one heard before it ("the last one")
    bool playing = false;
    bool repeatOn = false;

    // OPTIONS screen
    juce::Label titleLabel, subtitleLabel;
    juce::TextButton importButton  { "IMPORT AUDIO" };
    juce::TextButton monitorButton { "INPUT MONITOR\n(coming soon)" };

    // PLAYER screen
    juce::TextButton backButton    { "< Options" };
    juce::Label trackLabel;
    juce::Slider seekSlider;
    juce::Label timeLabel;
    juce::TextButton shuffleButton { "Shuffle" };
    juce::TextButton prevButton    { "|<  Prev" };
    juce::TextButton playButton    { "Play" };
    juce::TextButton nextButton    { "Next  >|" };
    juce::TextButton repeatButton  { "Repeat" };
    juce::Label notesLabel, promptLabel;
    juce::TextEditor notesEditor;
    juce::TextButton greaterButton { "> Better" };
    juce::TextButton lessButton    { "< Worse" };
    juce::TextButton revealButton  { "BIG REVEAL" };

    // REVEAL screen
    juce::Label revealTitle;
    juce::TextButton newShootoutButton { "Back to Options" };
    std::vector<std::unique_ptr<juce::Label>> revealNames;
    std::vector<std::unique_ptr<juce::TextEditor>> revealNotes;

    std::vector<juce::Component*> optionsComps, playerComps;
    std::unique_ptr<juce::FileChooser> chooser;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};
