#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <cmath>

namespace castingcouch
{

CastingCouchAudioProcessorEditor::CastingCouchAudioProcessorEditor(CastingCouchAudioProcessor& p)
    : AudioProcessorEditor(&p),
      audioProcessor(p),
      browserComponent(p.getDatabase(), p.getMixer()),
      mixerComponent(p.getMixer())
{
    setLookAndFeel(&studioLnf);
    setResizable(true, true);
    setResizeLimits(1024, 680, 7680, 4320);
    setSize(1400, 860);

    auto& mixer = audioProcessor.getMixer();

    // Transport Play/Stop
    playStopBtn.setClickingTogglesState(true);
    playStopBtn.setToggleState(mixer.isLocalPlaying(), juce::dontSendNotification);
    playStopBtn.setColour(juce::TextButton::buttonOnColourId, Theme::accentGreen);
    playStopBtn.onClick = [this]()
    {
        bool pState = playStopBtn.getToggleState();
        audioProcessor.getMixer().setLocalPlaying(pState);
        playStopBtn.setButtonText(pState ? "PLAYING" : "STOPPED");
    };
    playStopBtn.setButtonText(mixer.isLocalPlaying() ? "PLAYING" : "STOPPED");
    addAndMakeVisible(playStopBtn);

    // Host Sync
    hostSyncBtn.setToggleState(mixer.isHostSyncEnabled(), juce::dontSendNotification);
    hostSyncBtn.onClick = [this]()
    {
        audioProcessor.getMixer().setHostSyncEnabled(hostSyncBtn.getToggleState());
    };
    addAndMakeVisible(hostSyncBtn);

    // Drag-out mode: original file (for editing in the DAW) or a rendered copy at tempo/key/speed
    dragModeBox.addItem("Drag: Original", 1);
    dragModeBox.addItem("Drag: Rendered", 2);
    dragModeBox.setSelectedId(mixer.isDragOutRendered() ? 2 : 1, juce::dontSendNotification);
    dragModeBox.setTooltip("Dragging a sample out of the browser or a slot gives:\n"
                           "Original - the untouched source file\n"
                           "Rendered - a new WAV at the current tempo, key and speed");
    dragModeBox.onChange = [this]()
    {
        audioProcessor.getMixer().setDragOutRendered(dragModeBox.getSelectedId() == 2);
    };
    addAndMakeVisible(dragModeBox);

    // Master BPM: drop-down of common tempos (65-130 in 5s), text still editable
    for (int bpm = 65, id = 1; bpm <= 130; bpm += 5, ++id)
        bpmBox.addItem(juce::String(bpm), id);
    bpmBox.setEditableText(true);
    bpmBox.setTooltip("Master BPM - pick a tempo or type one (40-240)");
    showBpmInBox(mixer.getMasterBpm());
    bpmBox.onChange = [this]()
    {
        const double typed = bpmBox.getText().retainCharacters("0123456789.").getDoubleValue();
        if (typed > 0.0)
            setMasterBpmFromUI(typed);
        else
            showBpmInBox(audioProcessor.getMixer().getMasterBpm()); // reject junk text
    };
    addAndMakeVisible(bpmBox);

    // Quantize Grid
    quantizeBox.addItem("Quant: 1 Bar", 1);
    quantizeBox.addItem("Quant: 1/4", 2);
    quantizeBox.addItem("Quant: Off", 3);
    quantizeBox.setSelectedId(1, juce::dontSendNotification);
    quantizeBox.onChange = [this]()
    {
        int id = quantizeBox.getSelectedId();
        if (id == 1) audioProcessor.getMixer().setQuantizeGrid(MixerEngine::QuantizeGrid::OneBar);
        else if (id == 2) audioProcessor.getMixer().setQuantizeGrid(MixerEngine::QuantizeGrid::QuarterNote);
        else audioProcessor.getMixer().setQuantizeGrid(MixerEngine::QuantizeGrid::Immediate);
    };
    addAndMakeVisible(quantizeBox);

    // Target Root Key (Option 1 is "Any (All Keys)", followed by 12 pitch classes)
    static const char* kNotes[12] = {
        "C", "C# / Db", "D", "D# / Eb", "E", "F", "F# / Gb", "G", "G# / Ab", "A", "A# / Bb", "B"
    };
    rootKeyBox.addItem("Root: Any (All Keys)", 1);
    for (int i = 0; i < 12; ++i)
        rootKeyBox.addItem(juce::String("Root: ") + kNotes[i], i + 2);
    int curRoot = mixer.getTargetRootPitchClass();
    rootKeyBox.setSelectedId(curRoot < 0 ? 1 : curRoot + 2, juce::dontSendNotification);
    rootKeyBox.onChange = [this]() { updateHarmonyInEngineAndBrowser(); };
    addAndMakeVisible(rootKeyBox);

    // Target Scale Mode
    scaleModeBox.addItem("Mode: Minor", 1);
    scaleModeBox.addItem("Mode: Major", 2);
    scaleModeBox.setSelectedId(mixer.getTargetScaleMode() == ScaleMode::Major ? 2 : 1, juce::dontSendNotification);
    scaleModeBox.setEnabled(curRoot >= 0);
    scaleModeBox.onChange = [this]() { updateHarmonyInEngineAndBrowser(); };
    addAndMakeVisible(scaleModeBox);

    // Master Gain Slider
    masterGainSlider.setSliderStyle(juce::Slider::LinearHorizontal);
    masterGainSlider.setRange(-36.0, 6.0, 0.1);
    masterGainSlider.setValue(mixer.getMasterGainDb(), juce::dontSendNotification);
    masterGainSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 48, 22);
    masterGainSlider.setTextValueSuffix(" dB");
    masterGainSlider.onValueChange = [this]()
    {
        audioProcessor.getMixer().setMasterGainDb(static_cast<float>(masterGainSlider.getValue()));
    };
    addAndMakeVisible(masterGainSlider);

    maximizeBtn.onClick = [this]() { toggleMaximize(); };
    addAndMakeVisible(maximizeBtn);

    // Library Folder & Rescan buttons
    folderBtn.onClick = [this]() { chooseSampleFolder(); };
    addAndMakeVisible(folderBtn);

    scanBtn.setTooltip("Scan the library folder for new and changed samples");
    scanBtn.onClick = [this]() { audioProcessor.scanLibraryForChanges(); };
    addAndMakeVisible(scanBtn);

    rescanBtn.setTooltip("Read every sample in the library folder again");
    rescanBtn.onClick = [this]()
    {
        audioProcessor.setSampleLibraryFolder(audioProcessor.getSampleLibraryFolder(), true);
    };
    addAndMakeVisible(rescanBtn);

    loadStateBtn.onClick = [this]() { loadStateFromFile(); };
    addAndMakeVisible(loadStateBtn);

    saveStateBtn.onClick = [this]() { saveStateToFile(); };
    addAndMakeVisible(saveStateBtn);

    clearStateBtn.onClick = [this]() { clearState(); };
    addAndMakeVisible(clearStateBtn);

    statusLabel.setColour(juce::Label::textColourId, Theme::textSecondary);
    statusLabel.setFont(juce::FontOptions(12.0f));
    statusLabel.setJustificationType(juce::Justification::centredRight);
    addAndMakeVisible(statusLabel);

    browserComponent.setLibraryRootResolver([this]()
    {
        return audioProcessor.getSampleLibraryFolder();
    });

    // Connect Browser <-> Mixer callbacks
    browserComponent.onLoadSampleToSlot = [this](int slotIdx, const SampleRecord& rec)
    {
        audioProcessor.getMixer().loadSampleIntoSlot(slotIdx, rec);
        mixerComponent.refreshAllSlots();
    };
    browserComponent.onSlotsChanged = [this]()
    {
        mixerComponent.refreshAllSlots();
    };
    mixerComponent.onSlotsChanged = [this]()
    {
        browserComponent.repaint();
    };
    mixerComponent.onShowInTree = [this](const juce::String& filePath)
    {
        browserComponent.revealSampleInTree(filePath);
    };

    auto triggerStemSeparation = [this](const SampleRecord& source, StemOption option)
    {
        juce::Component::SafePointer<CastingCouchAudioProcessorEditor> safeThis(this);
        audioProcessor.separateStemToNextSlot(source, option, [safeThis](bool ok, const juce::String& err)
        {
            if (safeThis == nullptr)
                return;

            if (ok)
            {
                safeThis->mixerComponent.refreshAllSlots();
                safeThis->browserComponent.refreshGenreList();
                safeThis->browserComponent.runQuery();
            }
            else if (err.isNotEmpty())
            {
                auto opts = juce::MessageBoxOptions::makeOptionsOk(
                    juce::AlertWindow::WarningIcon,
                    "Stem Separation Failed",
                    err);
                juce::AlertWindow::showAsync(opts, nullptr);
            }
        });
    };
    browserComponent.onSeparateStem = triggerStemSeparation;
    mixerComponent.onSeparateStem = triggerStemSeparation;

    auto triggerDeleteSample = [this](const SampleRecord& rec)
    {
        auto opts = juce::MessageBoxOptions::makeOptionsOkCancel(
            juce::AlertWindow::WarningIcon,
            "Delete Sample",
            "Are you sure you want to delete \"" + rec.fileName + "\"?\n\n"
            "This will move the file to the Recycle Bin and remove it from the library.",
            "Delete",
            "Cancel",
            this);

        juce::Component::SafePointer<CastingCouchAudioProcessorEditor> safeThis(this);
        juce::AlertWindow::showAsync(opts, [safeThis, rec](int result)
        {
            if (safeThis == nullptr || result != 1)
                return;

            auto& mixer = safeThis->audioProcessor.getMixer();

            // Release any slot or preview voice holding this sample before deleting from disk
            auto previewAsset = mixer.getPreviewVoice().getCurrentAssetUI();
            if (previewAsset != nullptr && previewAsset->metadata.filePath == rec.filePath)
                mixer.clearSlot(-1);

            for (int s = 0; s < MixerEngine::kNumSlots; ++s)
            {
                auto slotAsset = mixer.getSlot(s).getCurrentAssetUI();
                if (slotAsset != nullptr && slotAsset->metadata.filePath == rec.filePath)
                    mixer.clearSlot(s);
            }

            safeThis->mixerComponent.refreshAllSlots();

            juce::File targetFile(rec.filePath);
            if (targetFile.existsAsFile())
            {
                targetFile.moveToTrash();
                if (targetFile.existsAsFile())
                {
                    auto errOpts = juce::MessageBoxOptions::makeOptionsOk(
                        juce::AlertWindow::WarningIcon,
                        "Delete Failed",
                        "Could not move \"" + rec.fileName + "\" to the Recycle Bin.\n"
                        "It may be in use by another application.");
                    juce::AlertWindow::showAsync(errOpts, nullptr);
                    return;
                }
            }

            safeThis->audioProcessor.getDatabase().deleteSampleByFilePath(rec.filePath);
            safeThis->browserComponent.refreshGenreList();
            safeThis->browserComponent.runQuery();
        });
    };
    browserComponent.onDeleteSample = triggerDeleteSample;
    browserComponent.onSetMasterBpm = [this](double bpm) { setMasterBpmFromUI(bpm); };
    mixerComponent.onDeleteSample = triggerDeleteSample;

    // Connect Scanner callbacks
    audioProcessor.getScanner().onScanBatchCommitted = [this]()
    {
        browserComponent.refreshGenreList();
        browserComponent.runQuery();
    };
    audioProcessor.getScanner().onScanFinished = [this]()
    {
        browserComponent.refreshGenreList();
        browserComponent.runQuery();
    };

    browserComponent.setTargetBpm(mixer.getMasterBpm());
    browserComponent.refreshGenreList();
    updateHarmonyInEngineAndBrowser();
    mixerComponent.refreshAllSlots();

    addAndMakeVisible(browserComponent);
    addAndMakeVisible(mixerComponent);

    startTimerHz(15);
}

CastingCouchAudioProcessorEditor::~CastingCouchAudioProcessorEditor()
{
    stopTimer();
    audioProcessor.getScanner().onScanBatchCommitted = nullptr;
    audioProcessor.getScanner().onScanFinished = nullptr;
    setLookAndFeel(nullptr);
}

void CastingCouchAudioProcessorEditor::updateHarmonyInEngineAndBrowser()
{
    int selId = rootKeyBox.getSelectedId();
    int rootPc = (selId <= 1) ? -1 : (selId - 2);
    ScaleMode mode = (scaleModeBox.getSelectedId() == 2) ? ScaleMode::Major : ScaleMode::Minor;

    scaleModeBox.setEnabled(rootPc >= 0);

    audioProcessor.setTargetHarmonyFromUI(rootPc, mode);
    browserComponent.setTargetHarmony(rootPc, mode);
    mixerComponent.refreshAllSlots();
    lastHarmonyChangeCount = audioProcessor.getHarmonyChangeCount();
}

// The key was changed by the host (its Key / Mode parameters): show it and search with it
void CastingCouchAudioProcessorEditor::showHarmonyFromEngine()
{
    auto& mixer = audioProcessor.getMixer();
    const int root = mixer.getTargetRootPitchClass();
    const ScaleMode mode = mixer.getTargetScaleMode() == ScaleMode::Major ? ScaleMode::Major : ScaleMode::Minor;

    rootKeyBox.setSelectedId(root < 0 ? 1 : root + 2, juce::dontSendNotification);
    scaleModeBox.setSelectedId(mode == ScaleMode::Major ? 2 : 1, juce::dontSendNotification);
    scaleModeBox.setEnabled(root >= 0);
    browserComponent.setTargetHarmony(root, mode);
    mixerComponent.refreshAllSlots();
    lastHarmonyChangeCount = audioProcessor.getHarmonyChangeCount();
}

void CastingCouchAudioProcessorEditor::parentHierarchyChanged()
{
    juce::AudioProcessorEditor::parentHierarchyChanged();

    if (audioProcessor.wrapperType == juce::AudioProcessor::wrapperType_Standalone)
    {
        if (!hasInitialMaximized)
        {
            hasInitialMaximized = true;
            juce::MessageManager::callAsync([thisSafe = juce::Component::SafePointer<CastingCouchAudioProcessorEditor>(this)]()
            {
                if (thisSafe != nullptr && !thisSafe->isMaximized)
                {
                    if (auto* doc = thisSafe->findParentComponentOfClass<juce::DocumentWindow>())
                        doc->setTitleBarButtonsRequired(juce::DocumentWindow::allButtons, false);

                    thisSafe->toggleMaximize();
                }
            });
        }
    }
}

void CastingCouchAudioProcessorEditor::toggleMaximize()
{
    // Standalone: the editor lives inside a JUCE DocumentWindow -> use real full screen (taskbar stays visible).
    if (auto* window = findParentComponentOfClass<juce::ResizableWindow>())
    {
        if (auto* doc = findParentComponentOfClass<juce::DocumentWindow>())
            doc->setTitleBarButtonsRequired(juce::DocumentWindow::allButtons, false);

        if (!isMaximized)
        {
            restoreBounds = window->getBounds();
            if (restoreBounds.isEmpty() || restoreBounds.getWidth() < 500)
                restoreBounds = juce::Rectangle<int>(100, 100, 1400, 860);

            if (auto* display = juce::Desktop::getInstance().getDisplays().getDisplayForRect(window->getScreenBounds()))
                window->setBounds(display->userArea);
        }
        else if (!restoreBounds.isEmpty())
        {
            window->setBounds(restoreBounds);
        }
    }
    else
    {
        // Plugin inside a DAW: grow the editor to the monitor's usable area; the host resizes its window.
        if (!isMaximized)
        {
            restoreBounds = getBounds();
            if (auto* display = juce::Desktop::getInstance().getDisplays().getDisplayForRect(getScreenBounds()))
            {
                auto area = display->userArea;
                setSize(area.getWidth(), area.getHeight() - 40); // leave room for the host title bar
                if (auto* top = getTopLevelComponent(); top != nullptr && top != this)
                    top->setTopLeftPosition(area.getX(), area.getY());
            }
        }
        else if (!restoreBounds.isEmpty())
        {
            setSize(restoreBounds.getWidth(), restoreBounds.getHeight());
        }
    }

    isMaximized = !isMaximized;
    maximizeBtn.setButtonText(isMaximized ? "Restore" : "Maximize");
}

void CastingCouchAudioProcessorEditor::chooseSampleFolder()
{
    folderChooser = std::make_unique<juce::FileChooser>(
        "Select Sample Library Root Folder",
        audioProcessor.getSampleLibraryFolder());

    auto chooserFlags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories;
    folderChooser->launchAsync(chooserFlags, [this](const juce::FileChooser& chooser)
    {
        auto chosen = chooser.getResult();
        if (chosen.isDirectory())
            audioProcessor.setSampleLibraryFolder(chosen, false);
    });
}

void CastingCouchAudioProcessorEditor::setMasterBpmFromUI(double bpm)
{
    auto& mixer = audioProcessor.getMixer();
    mixer.setMasterBpm(bpm); // clamps to 40-240
    const double applied = mixer.getMasterBpm();
    showBpmInBox(applied);
    browserComponent.setTargetBpm(applied);
}

void CastingCouchAudioProcessorEditor::showBpmInBox(double bpm)
{
    const double rounded = std::round(bpm * 10.0) / 10.0;
    bpmBox.setText(juce::String(rounded, (rounded == std::floor(rounded)) ? 0 : 1), juce::dontSendNotification);
}

void CastingCouchAudioProcessorEditor::timerCallback()
{
    auto& mixer = audioProcessor.getMixer();
    auto& scanner = audioProcessor.getScanner();

    if (audioProcessor.getHarmonyChangeCount() != lastHarmonyChangeCount)
        showHarmonyFromEngine();

    // The transport can be started and stopped by the host (Halloumi Shuffler's play and pause)
    if (playStopBtn.getToggleState() != mixer.isLocalPlaying())
    {
        playStopBtn.setToggleState(mixer.isLocalPlaying(), juce::dontSendNotification);
        playStopBtn.setButtonText(mixer.isLocalPlaying() ? "PLAYING" : "STOPPED");
    }

    if (mixer.isHostCurrentlyProvidingTempo())
    {
        double hostBpm = mixer.getMasterBpm();
        if (std::abs(bpmBox.getText().getDoubleValue() - hostBpm) > 0.05)
        {
            showBpmInBox(hostBpm);
            browserComponent.setTargetBpm(hostBpm);
        }
    }

    juce::String libPath = audioProcessor.getSampleLibraryFolder().getFullPathName();
    juce::String status = scanner.getCurrentStatus();
    auto& stemSep = audioProcessor.getStemSeparator();
    if (stemSep.isBusy())
    {
        auto stemStatus = stemSep.getStatusText();
        if (stemStatus.isNotEmpty())
            status = stemStatus;
    }
    statusLabel.setText(libPath + "  |  " + status, juce::dontSendNotification);
    repaint(0, 0, getWidth(), 72);
}

void CastingCouchAudioProcessorEditor::paint(juce::Graphics& g)
{
    g.fillAll(Theme::bgDarkest);

    // Top Master Header Bar
    juce::Rectangle<int> topHeader(0, 0, getWidth(), 42);
    g.setColour(Theme::bgHeader);
    g.fillRect(topHeader);
    g.setColour(Theme::borderSubtle);
    g.drawHorizontalLine(41, 0.0f, static_cast<float>(getWidth()));

    // Brand Logo & Beat Counter
    g.setColour(Theme::accentOrange);
    g.setFont(juce::FontOptions(17.0f, juce::Font::bold));
    g.drawText("CASTINGCOUCH", 14, 0, 150, 42, juce::Justification::centredLeft, false);

    double beatPos = audioProcessor.getMixer().getCurrentBeatPosition();
    int bar = static_cast<int>(std::floor(beatPos / 4.0)) + 1;
    int beat = (static_cast<int>(std::floor(beatPos)) % 4) + 1;
    g.setColour(Theme::accentCyan);
    g.setFont(juce::FontOptions(12.5f, juce::Font::bold));
    g.drawText(juce::String::formatted("BAR %02d.%d", bar, beat), 160, 0, 78, 42, juce::Justification::centredLeft, false);

    // Master Peak LED bar
    float mPeak = audioProcessor.getMixer().getMasterPeakLevel();
    if (mPeak > 0.005f)
    {
        auto mBounds = masterGainSlider.getBounds();
        int mw = static_cast<int>(juce::jlimit(0.0f, 1.0f, mPeak) * static_cast<float>(mBounds.getWidth() - 50));
        g.setColour(mPeak > 0.92f ? Theme::accentRed : Theme::accentGreen);
        g.fillRect(mBounds.getX(), mBounds.getBottom() - 3, mw, 2);
    }
}

void CastingCouchAudioProcessorEditor::resized()
{
    auto area = getLocalBounds();

    // Row 1: Master Transport & Harmonic Target Bar
    auto headerRow = area.removeFromTop(42).reduced(8, 7);
    headerRow.removeFromLeft(235); // Brand + Beat counter space

    playStopBtn.setBounds(headerRow.removeFromLeft(76));
    headerRow.removeFromLeft(6);
    hostSyncBtn.setBounds(headerRow.removeFromLeft(84));
    headerRow.removeFromLeft(4);
    bpmBox.setBounds(headerRow.removeFromLeft(116));
    headerRow.removeFromLeft(8);
    quantizeBox.setBounds(headerRow.removeFromLeft(108));
    headerRow.removeFromLeft(10);
    rootKeyBox.setBounds(headerRow.removeFromLeft(148));
    headerRow.removeFromLeft(6);
    scaleModeBox.setBounds(headerRow.removeFromLeft(112));

    maximizeBtn.setBounds(headerRow.removeFromRight(80));
    headerRow.removeFromRight(8);
    masterGainSlider.setBounds(headerRow.removeFromRight(145));

    // Row 2: Library Path & Scanner Status Bar
    auto libRow = area.removeFromTop(28).reduced(8, 2);
    folderBtn.setBounds(libRow.removeFromLeft(80));
    libRow.removeFromLeft(6);
    scanBtn.setBounds(libRow.removeFromLeft(60));
    libRow.removeFromLeft(6);
    rescanBtn.setBounds(libRow.removeFromLeft(68));
    libRow.removeFromLeft(8);

    clearStateBtn.setBounds(libRow.removeFromRight(86));
    libRow.removeFromRight(6);
    saveStateBtn.setBounds(libRow.removeFromRight(86));
    libRow.removeFromRight(6);
    loadStateBtn.setBounds(libRow.removeFromRight(86));
    libRow.removeFromRight(8);
    dragModeBox.setBounds(libRow.removeFromRight(130));
    libRow.removeFromRight(8);

    statusLabel.setBounds(libRow);

    // Split Browser (Top 48%) & 8-Slot Mixer (Bottom 52%)
    area.reduce(8, 4);
    int browserH = static_cast<int>(static_cast<float>(area.getHeight()) * 0.46f);
    browserComponent.setBounds(area.removeFromTop(browserH));
    area.removeFromTop(6);
    mixerComponent.setBounds(area);
}

static std::unique_ptr<juce::PropertiesFile> openUiPrefs()
{
    auto dir = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
                   .getChildFile("CastingCouch");
    dir.createDirectory();
    juce::PropertiesFile::Options opts;
    opts.storageFormat = juce::PropertiesFile::storeAsXML;
    return std::make_unique<juce::PropertiesFile>(dir.getChildFile("CastingCouchUI.prefs"), opts);
}

juce::File CastingCouchAudioProcessorEditor::getLastStateDirectory()
{
    auto prefs = openUiPrefs();
    juce::File dir(prefs->getValue("lastStateDir"));
    if (dir.isDirectory())
        return dir;
    return juce::File::getSpecialLocation(juce::File::userDocumentsDirectory);
}

void CastingCouchAudioProcessorEditor::setLastStateDirectory(const juce::File& dir)
{
    if (!dir.isDirectory())
        return;
    auto prefs = openUiPrefs();
    prefs->setValue("lastStateDir", dir.getFullPathName());
    prefs->saveIfNeeded();
}

void CastingCouchAudioProcessorEditor::clearState()
{
    auto opts = juce::MessageBoxOptions::makeOptionsOkCancel(
        juce::AlertWindow::QuestionIcon,
        "Clear State",
        "Clear all slots and reset volumes, mutes, solos, pitch, key and tempo to defaults?",
        "Clear", "Cancel", this);
    juce::AlertWindow::showAsync(opts, [safeThis = juce::Component::SafePointer<CastingCouchAudioProcessorEditor>(this)](int result)
    {
        if (result != 1 || safeThis == nullptr)
            return;
        safeThis->audioProcessor.resetState();
        safeThis->updateUIFromProcessorState();
    });
}

void CastingCouchAudioProcessorEditor::saveStateToFile()
{
    stateChooser = std::make_unique<juce::FileChooser>(
        "Save CastingCouch State",
        getLastStateDirectory().getChildFile("MyStack.ccstate"),
        "*.ccstate");

    auto chooserFlags = juce::FileBrowserComponent::saveMode |
                 juce::FileBrowserComponent::canSelectFiles |
                 juce::FileBrowserComponent::warnAboutOverwriting;

    stateChooser->launchAsync(chooserFlags, [this](const juce::FileChooser& fc)
    {
        auto result = fc.getResult();
        if (result == juce::File())
            return;

        if (!result.hasFileExtension(".ccstate"))
            result = result.withFileExtension(".ccstate");

        setLastStateDirectory(result.getParentDirectory());

        juce::MemoryBlock data;
        audioProcessor.getStateInformation(data);

        if (!result.replaceWithData(data.getData(), data.getSize()))
        {
            auto opts = juce::MessageBoxOptions::makeOptionsOk(
                juce::AlertWindow::WarningIcon,
                "Error whilst saving",
                "Couldn't write to the specified file!");
            juce::AlertWindow::showAsync(opts, nullptr);
        }
    });
}

void CastingCouchAudioProcessorEditor::loadStateFromFile()
{
    stateChooser = std::make_unique<juce::FileChooser>(
        "Load CastingCouch State",
        getLastStateDirectory(),
        "*.ccstate");

    auto chooserFlags = juce::FileBrowserComponent::openMode |
                 juce::FileBrowserComponent::canSelectFiles;

    stateChooser->launchAsync(chooserFlags, [this](const juce::FileChooser& fc)
    {
        auto result = fc.getResult();
        if (result == juce::File() || !result.existsAsFile())
            return;

        setLastStateDirectory(result.getParentDirectory());

        juce::MemoryBlock data;
        if (result.loadFileAsData(data) && data.getSize() > 0)
        {
            audioProcessor.setStateInformation(data.getData(), static_cast<int>(data.getSize()));
            updateUIFromProcessorState();
        }
    });
}

void CastingCouchAudioProcessorEditor::updateUIFromProcessorState()
{
    auto& mixer = audioProcessor.getMixer();
    int curRoot = mixer.getTargetRootPitchClass();
    rootKeyBox.setSelectedId(curRoot < 0 ? 1 : curRoot + 2, juce::dontSendNotification);
    scaleModeBox.setSelectedId(mixer.getTargetScaleMode() == ScaleMode::Major ? 2 : 1, juce::dontSendNotification);
    scaleModeBox.setEnabled(curRoot >= 0);
    showBpmInBox(mixer.getMasterBpm());
    browserComponent.setTargetBpm(mixer.getMasterBpm());
    masterGainSlider.setValue(mixer.getMasterGainDb(), juce::dontSendNotification);
    hostSyncBtn.setToggleState(mixer.isHostSyncEnabled(), juce::dontSendNotification);
    dragModeBox.setSelectedId(mixer.isDragOutRendered() ? 2 : 1, juce::dontSendNotification);

    auto qg = mixer.getQuantizeGrid();
    int qId = 1;
    if (qg == MixerEngine::QuantizeGrid::QuarterNote) qId = 2;
    else if (qg == MixerEngine::QuantizeGrid::Immediate) qId = 3;
    quantizeBox.setSelectedId(qId, juce::dontSendNotification);

    mixerComponent.refreshAllSlots();
    updateHarmonyInEngineAndBrowser();
}

} // namespace castingcouch
