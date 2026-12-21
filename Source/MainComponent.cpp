#include "MainComponent.h"
#include <random>
#include <numeric>

//==============================================================================
MainComponent::MainComponent()
{
    formatManager.registerBasicFormats();       // teaches JUCE to read WAV, AIFF, FLAC, MP3...
    readAheadThread.startThread();              // background thread that reads files ahead of playback

    // Helper: adds a component but keeps it hidden until its screen is shown
    auto addTo = [this] (juce::Component& c, std::vector<juce::Component*>& group)
    {
        addChildComponent (c);
        group.push_back (&c);
    };

    // ---------------------------------------------------------------- OPTIONS
    titleLabel.setText ("FIRST PERSON SHOOTER (FPS)", juce::dontSendNotification);
    titleLabel.setFont (titleLabel.getFont().withHeight (40.0f).boldened());
    titleLabel.setJustificationType (juce::Justification::centred);
    subtitleLabel.setText ("A blind shootout for mics, instruments and mixes", juce::dontSendNotification);
    subtitleLabel.setFont (subtitleLabel.getFont().withHeight (18.0f));
    subtitleLabel.setJustificationType (juce::Justification::centred);

    importButton.onClick = [this] { openChooser(); };
    monitorButton.setEnabled (false);                       // next feature

    addTo (titleLabel, optionsComps);
    addTo (subtitleLabel, optionsComps);
    addTo (importButton, optionsComps);
    addTo (monitorButton, optionsComps);

    // ----------------------------------------------------------------- PLAYER
    backButton.onClick = [this] { backToOptions(); };

    trackLabel.setFont (trackLabel.getFont().withHeight (26.0f).boldened());
    trackLabel.setJustificationType (juce::Justification::centred);

    seekSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    seekSlider.setRange (0.0, 1.0, 0.0);
    seekSlider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    seekSlider.onValueChange = [this]       // only fires when the USER drags (the timer sets it silently)
    {
        if (! sources.empty() && songLength > 0.0)
            seekAll (seekSlider.getValue() * songLength);
    };
    timeLabel.setJustificationType (juce::Justification::centredRight);

    shuffleButton.onClick = [this] { reshuffleOrder(); };
    prevButton.onClick    = [this] { stepSource (-1); };
    playButton.onClick    = [this] { togglePlay(); };
    nextButton.onClick    = [this] { stepSource (+1); };
    repeatButton.setClickingTogglesState (true);
    repeatButton.setColour (juce::TextButton::buttonOnColourId, juce::Colours::steelblue);
    repeatButton.onClick  = [this] { repeatOn = repeatButton.getToggleState(); };

    notesLabel.setText ("Notes on this source", juce::dontSendNotification);
    notesEditor.setMultiLine (true);
    notesEditor.setReturnKeyStartsNewLine (true);
    notesEditor.setTextToShowWhenEmpty ("Type your notes here...", juce::Colours::grey);
    notesEditor.onTextChange = [this]
    {
        if (selectedIndex >= 0 && selectedIndex < (int) sources.size())
            sources[(size_t) selectedIndex]->notes = notesEditor.getText();
    };

    promptLabel.setJustificationType (juce::Justification::topLeft);
    promptLabel.setFont (promptLabel.getFont().withHeight (16.0f));

    for (auto* b : { &greaterButton, &lessButton })
    {
        b->setClickingTogglesState (true);
        b->setRadioGroupId (2001);
    }
    greaterButton.setColour (juce::TextButton::buttonOnColourId, juce::Colours::seagreen);
    lessButton.setColour    (juce::TextButton::buttonOnColourId, juce::Colours::indianred);
    greaterButton.onClick = [this] { setVerdict (+1); };
    lessButton.onClick    = [this] { setVerdict (-1); };

    revealButton.setColour (juce::TextButton::buttonColourId, juce::Colours::darkorange);
    revealButton.setColour (juce::TextButton::textColourOffId, juce::Colours::white);
    revealButton.onClick = [this] { showReveal(); };

    for (auto* c : std::initializer_list<juce::Component*> { &backButton, &trackLabel, &seekSlider, &timeLabel,
                                                              &shuffleButton, &prevButton, &playButton, &nextButton,
                                                              &repeatButton, &notesLabel, &notesEditor, &promptLabel,
                                                              &greaterButton, &lessButton, &revealButton })
        addTo (*c, playerComps);

    // ----------------------------------------------------------------- REVEAL
    revealTitle.setText ("THE BIG REVEAL", juce::dontSendNotification);
    revealTitle.setFont (revealTitle.getFont().withHeight (28.0f).boldened());
    newShootoutButton.onClick = [this] { backToOptions(); };
    addChildComponent (revealTitle);
    addChildComponent (newShootoutButton);

    setScreen (Screen::options);
    setSize (900, 600);

    // 0 inputs, 2 outputs. (Live inputs come with Input Monitor mode.)
    setAudioChannels (0, 2);
    startTimerHz (30);
}

MainComponent::~MainComponent()
{
    stopTimer();
    shutdownAudio();
    readAheadThread.stopThread (2000);
}

//==============================================================================
// AUDIO
//==============================================================================
void MainComponent::prepareToPlay (int samplesPerBlockExpected, double sampleRate)
{
    currentBlockSize  = samplesPerBlockExpected;
    currentSampleRate = sampleRate;
    tempBuffer.setSize (2, samplesPerBlockExpected);

    const juce::ScopedLock lock (sourceLock);
    for (auto& s : sources)
        s->transport.prepareToPlay (samplesPerBlockExpected, sampleRate);
}

void MainComponent::releaseResources()
{
    const juce::ScopedLock lock (sourceLock);
    for (auto& s : sources)
        s->transport.releaseResources();
}

void MainComponent::getNextAudioBlock (const juce::AudioSourceChannelInfo& info)
{
    info.clearActiveBufferRegion();

    // If the UI is busy (loading files, seeking, starting playback) just output
    // silence for this one block. Those operations hold this lock so that every
    // source is started / moved together and never ends up a block out of sync.
    const juce::ScopedTryLock lock (sourceLock);
    if (! lock.isLocked())
        return;

    const int numSamples = info.numSamples;
    const int outChans   = info.buffer->getNumChannels();
    const int active     = activeIndex.load();

    tempBuffer.setSize (2, numSamples, false, false, true);

    // EVERY source is read on EVERY block, even silent ones. That keeps them
    // perfectly time-aligned, so switching A->B lands at the same moment of the song.
    for (int i = 0; i < (int) sources.size(); ++i)
    {
        auto& s = *sources[(size_t) i];

        tempBuffer.clear();
        juce::AudioSourceChannelInfo tempInfo (&tempBuffer, 0, numSamples);
        s.transport.getNextAudioBlock (tempInfo);

        // Crossfade: ramp from where the gain was to where it should be across
        // this block, so switching never clicks.
        const float target = (i == active) ? 1.0f : 0.0f;

        if (s.gain > 0.0f || target > 0.0f)
            for (int ch = 0; ch < outChans; ++ch)
                info.buffer->addFromWithRamp (ch, info.startSample,
                                              tempBuffer.getReadPointer (juce::jmin (ch, 1)),
                                              numSamples, s.gain, target);
        s.gain = target;
    }
}

//==============================================================================
// SCREENS
//==============================================================================
void MainComponent::setScreen (Screen newScreen)
{
    currentScreen = newScreen;

    for (auto* c : optionsComps) c->setVisible (newScreen == Screen::options);
    for (auto* c : playerComps)  c->setVisible (newScreen == Screen::player);

    const bool onReveal = (newScreen == Screen::reveal);
    revealTitle.setVisible (onReveal);
    newShootoutButton.setVisible (onReveal);
    for (auto& l : revealNames) l->setVisible (onReveal);
    for (auto& e : revealNotes) e->setVisible (onReveal);

    resized();
    repaint();
}

void MainComponent::backToOptions()
{
    pausePlayback();
    activeIndex = -1;

    revealNames.clear();
    revealNotes.clear();

    std::vector<std::unique_ptr<Source>> old;
    {
        const juce::ScopedLock lock (sourceLock);
        old = std::move (sources);
        sources.clear();
    }
    old.clear();                // files are closed outside the lock

    order.clear();
    selectedIndex = previousIndex = -1;
    songLength = 0.0;
    setScreen (Screen::options);
}

//==============================================================================
// LOADING + THE BLINDING STEP
//==============================================================================
void MainComponent::openChooser()
{
    chooser = std::make_unique<juce::FileChooser> ("Select 2-6 audio files to compare",
                                                   juce::File{},
                                                   "*.wav;*.aif;*.aiff;*.flac;*.mp3");

    auto chooserFlags = juce::FileBrowserComponent::openMode
                      | juce::FileBrowserComponent::canSelectFiles
                      | juce::FileBrowserComponent::canSelectMultipleItems;

    chooser->launchAsync (chooserFlags, [this] (const juce::FileChooser& fc)
    {
        auto results = fc.getResults();
        if (results.size() > 0)
            loadFiles (results);
    });
}

void MainComponent::loadFiles (const juce::Array<juce::File>& files)
{
    pausePlayback();

    std::vector<std::unique_ptr<Source>> newSources;
    int unreadable = 0;

    for (auto& f : files)
    {
        if ((int) newSources.size() >= maxSources)
            break;

        auto* reader = formatManager.createReaderFor (f);
        if (reader == nullptr)
        {
            ++unreadable;
            continue;
        }

        auto s = std::make_unique<Source>();
        s->file = f;
        s->readerSource = std::make_unique<juce::AudioFormatReaderSource> (reader, true);
        s->transport.setSource (s->readerSource.get(), 32768, &readAheadThread, reader->sampleRate);
        s->transport.prepareToPlay (currentBlockSize, currentSampleRate);
        newSources.push_back (std::move (s));
    }

    if (newSources.size() < 2)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                "Need at least 2 files",
                                                "Pick 2 to 6 readable audio files (WAV, AIFF, FLAC or MP3)."
                                                + juce::String (unreadable > 0 ? "\n\n" + juce::String (unreadable) + " file(s) could not be read." : ""));
        return;
    }

    if (files.size() > maxSources)
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon,
                                                "Only 6 sources at a time",
                                                "The first 6 files were loaded.");

    // *** THE BLINDING STEP ***
    // Shuffle the files, THEN hand out the labels. From here on "Source A" is just
    // whichever file landed first: nothing on screen links a label to a file name
    // until Reveal.
    std::random_device rd;
    std::mt19937 rng (rd());
    std::shuffle (newSources.begin(), newSources.end(), rng);

    double shortest = std::numeric_limits<double>::max();
    for (size_t i = 0; i < newSources.size(); ++i)
    {
        newSources[i]->label = juce::String::charToString ((juce::juce_wchar) ('A' + (int) i));
        shortest = juce::jmin (shortest, newSources[i]->transport.getLengthInSeconds());
    }

    std::vector<std::unique_ptr<Source>> old;
    {
        const juce::ScopedLock lock (sourceLock);
        activeIndex = -1;
        old = std::move (sources);
        sources = std::move (newSources);
    }
    old.clear();

    songLength = shortest;

    order.resize (sources.size());
    std::iota (order.begin(), order.end(), 0);
    std::shuffle (order.begin(), order.end(), rng);      // random listening order too

    selectedIndex = previousIndex = -1;
    seekSlider.setValue (0.0, juce::dontSendNotification);
    timeLabel.setText ("0:00 / " + formatTime (songLength), juce::dontSendNotification);
    playButton.setButtonText ("Play");

    setScreen (Screen::player);
    selectSource (order.front());
}

//==============================================================================
// PLAYER
//==============================================================================
int MainComponent::positionInOrder (int sourceIndex) const
{
    for (size_t i = 0; i < order.size(); ++i)
        if (order[i] == sourceIndex)
            return (int) i;
    return 0;
}

void MainComponent::selectSource (int index)
{
    if (index < 0 || index >= (int) sources.size())
        return;

    commitNotes();                              // never lose what was typed for the source we're leaving

    if (index != selectedIndex)
        previousIndex = selectedIndex;          // "the last one" (-1 for the very first source)

    selectedIndex = index;
    activeIndex = index;                        // tells the audio thread which source to fade up

    notesEditor.setText (sources[(size_t) index]->notes, false);
    refreshTrackLabel();
    refreshVerdictButtons();
}

void MainComponent::commitNotes()
{
    // TextEditor reports changes asynchronously, so we also save explicitly at the
    // moments that matter (switching source, revealing).
    if (selectedIndex >= 0 && selectedIndex < (int) sources.size())
        sources[(size_t) selectedIndex]->notes = notesEditor.getText();
}

void MainComponent::stepSource (int delta)
{
    if (sources.empty())
        return;

    const int n = (int) order.size();
    const int pos = positionInOrder (selectedIndex);
    selectSource (order[(size_t) (((pos + delta) % n + n) % n)]);
}

void MainComponent::reshuffleOrder()
{
    if (order.size() < 2)
        return;

    std::random_device rd;
    std::mt19937 rng (rd());
    std::shuffle (order.begin(), order.end(), rng);
    refreshTrackLabel();
}

void MainComponent::refreshTrackLabel()
{
    if (selectedIndex < 0)
        return;

    trackLabel.setText ("Source " + sources[(size_t) selectedIndex]->label
                        + "    (" + juce::String (positionInOrder (selectedIndex) + 1)
                        + " of " + juce::String ((int) sources.size()) + ")",
                        juce::dontSendNotification);
}

void MainComponent::refreshVerdictButtons()
{
    const bool canCompare = previousIndex >= 0 && selectedIndex >= 0 && previousIndex != selectedIndex;

    greaterButton.setEnabled (canCompare);
    lessButton.setEnabled (canCompare);

    if (! canCompare)
    {
        promptLabel.setText ("Listen to a second source to compare.", juce::dontSendNotification);
        greaterButton.setToggleState (false, juce::dontSendNotification);
        lessButton.setToggleState (false, juce::dontSendNotification);
        return;
    }

    auto& cur  = *sources[(size_t) selectedIndex];
    auto& prev = *sources[(size_t) previousIndex];

    promptLabel.setText ("Is Source " + cur.label + " better or worse than the last one you heard (Source "
                         + prev.label + ")?", juce::dontSendNotification);

    const bool answered = cur.verdict != 0 && cur.comparedToLabel == prev.label;
    greaterButton.setToggleState (answered && cur.verdict > 0, juce::dontSendNotification);
    lessButton.setToggleState    (answered && cur.verdict < 0, juce::dontSendNotification);
}

void MainComponent::setVerdict (int verdict)
{
    if (selectedIndex < 0 || previousIndex < 0)
        return;

    auto& cur = *sources[(size_t) selectedIndex];
    cur.verdict = verdict;
    cur.comparedToLabel = sources[(size_t) previousIndex]->label;
}

//==============================================================================
// TRANSPORT
// Every operation that touches ALL transports takes sourceLock, so the audio
// thread can't run a block half-way through and leave the sources misaligned.
//==============================================================================
void MainComponent::togglePlay()
{
    if (sources.empty())
        return;

    if (playing)
    {
        pausePlayback();
        return;
    }

    {
        const juce::ScopedLock lock (sourceLock);

        if (sources.front()->transport.getCurrentPosition() >= songLength - 0.05)
            for (auto& s : sources)
                s->transport.setPosition (0.0);

        for (auto& s : sources)
            s->transport.start();
    }

    playing = true;
    playButton.setButtonText ("Pause");
}

void MainComponent::pausePlayback()
{
    {
        const juce::ScopedLock lock (sourceLock);
        for (auto& s : sources)
            s->transport.stop();
    }

    playing = false;
    playButton.setButtonText ("Play");
}

void MainComponent::seekAll (double seconds)
{
    seconds = juce::jlimit (0.0, songLength, seconds);

    const juce::ScopedLock lock (sourceLock);
    for (auto& s : sources)
        s->transport.setPosition (seconds);
}

void MainComponent::timerCallback()
{
    if (currentScreen != Screen::player || sources.empty() || songLength <= 0.0)
        return;

    const double pos = sources.front()->transport.getCurrentPosition();

    seekSlider.setValue (juce::jlimit (0.0, 1.0, pos / songLength), juce::dontSendNotification);
    timeLabel.setText (formatTime (pos) + " / " + formatTime (songLength), juce::dontSendNotification);

    // End of the song (the shortest file sets the length)
    if (playing && pos >= songLength - 0.05)
    {
        if (repeatOn)
        {
            const juce::ScopedLock lock (sourceLock);
            for (auto& s : sources)
            {
                s->transport.setPosition (0.0);
                s->transport.start();           // sources that already hit their end have stopped themselves
            }
        }
        else
        {
            pausePlayback();
            seekAll (0.0);
        }
    }
}

juce::String MainComponent::formatTime (double seconds)
{
    const int total = (int) seconds;
    return juce::String (total / 60) + ":" + juce::String (total % 60).paddedLeft ('0', 2);
}

//==============================================================================
// REVEAL
//==============================================================================
void MainComponent::showReveal()
{
    if (sources.empty())
        return;

    commitNotes();
    pausePlayback();
    activeIndex = -1;           // silence

    revealNames.clear();
    revealNotes.clear();

    for (auto& sp : sources)
    {
        auto& s = *sp;

        juce::String text = "SOURCE " + s.label + ":  " + s.file.getFileNameWithoutExtension();
        if (s.verdict > 0)       text << "\n> better than Source " << s.comparedToLabel;
        else if (s.verdict < 0)  text << "\n< worse than Source " << s.comparedToLabel;
        else                     text << "\n(no comparison recorded)";

        auto name = std::make_unique<juce::Label>();
        name->setText (text, juce::dontSendNotification);
        name->setFont (name->getFont().withHeight (16.0f));
        name->setJustificationType (juce::Justification::topLeft);
        addChildComponent (*name);

        auto notes = std::make_unique<juce::TextEditor>();
        notes->setMultiLine (true);
        notes->setReadOnly (true);
        notes->setText (s.notes.isEmpty() ? juce::String ("(no notes)") : s.notes, false);
        addChildComponent (*notes);

        revealNames.push_back (std::move (name));
        revealNotes.push_back (std::move (notes));
    }

    setScreen (Screen::reveal);
}

//==============================================================================
// LAYOUT
//==============================================================================
void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (getLookAndFeel().findColour (juce::ResizableWindow::backgroundColourId));
}

void MainComponent::resized()
{
    auto area = getLocalBounds().reduced (20);

    if (currentScreen == Screen::options)
    {
        auto top = area.removeFromTop (juce::jmax (100, area.getHeight() / 4));
        titleLabel.setBounds (top.removeFromTop (top.getHeight() * 2 / 3));
        subtitleLabel.setBounds (top);

        auto buttons = area.withSizeKeepingCentre (juce::jmin (area.getWidth(), 700),
                                                   juce::jmin (area.getHeight(), 220));
        importButton.setBounds  (buttons.removeFromLeft (buttons.getWidth() / 2).reduced (12));
        monitorButton.setBounds (buttons.reduced (12));
    }
    else if (currentScreen == Screen::player)
    {
        auto topRow = area.removeFromTop (36);
        backButton.setBounds (topRow.removeFromLeft (110));
        trackLabel.setBounds (topRow.reduced (10, 0));

        area.removeFromTop (14);
        auto seekRow = area.removeFromTop (28);
        timeLabel.setBounds (seekRow.removeFromRight (120));
        seekSlider.setBounds (seekRow);

        area.removeFromTop (10);
        auto transport = area.removeFromTop (44).withSizeKeepingCentre (juce::jmin (area.getWidth(), 600), 44);
        const int bw = transport.getWidth() / 5;
        for (auto* b : { &shuffleButton, &prevButton, &playButton, &nextButton })
            b->setBounds (transport.removeFromLeft (bw).reduced (4, 0));
        repeatButton.setBounds (transport.reduced (4, 0));

        area.removeFromTop (18);
        auto right = area.removeFromRight (juce::jmax (240, area.getWidth() * 2 / 5));
        area.removeFromRight (16);

        notesLabel.setBounds (area.removeFromTop (24));
        notesEditor.setBounds (area);

        promptLabel.setBounds (right.removeFromTop (80));
        auto verdictRow = right.removeFromTop (44);
        greaterButton.setBounds (verdictRow.removeFromLeft (verdictRow.getWidth() / 2).reduced (4, 0));
        lessButton.setBounds (verdictRow.reduced (4, 0));
        revealButton.setBounds (right.removeFromBottom (56));
    }
    else    // reveal
    {
        auto top = area.removeFromTop (40);
        newShootoutButton.setBounds (top.removeFromRight (160));
        revealTitle.setBounds (top);
        area.removeFromTop (10);

        const int n = (int) revealNames.size();
        if (n == 0)
            return;

        const int cols = juce::jmin (n, 3);
        const int rows = (n + cols - 1) / cols;
        const int cellW = area.getWidth() / cols;
        const int cellH = area.getHeight() / rows;

        for (int i = 0; i < n; ++i)
        {
            auto cell = juce::Rectangle<int> (area.getX() + (i % cols) * cellW,
                                              area.getY() + (i / cols) * cellH,
                                              cellW, cellH).reduced (8);
            revealNames[(size_t) i]->setBounds (cell.removeFromTop (48));
            revealNotes[(size_t) i]->setBounds (cell);
        }
    }
}
