#pragma once

#include <JuceHeader.h>
#include "PluginProcessor.h"
#include "UI/Theme.h"
#include "UI/BrowserComponent.h"
#include "UI/MixerComponent.h"

namespace castingcouch
{

class CastingCouchAudioProcessorEditor : public juce::AudioProcessorEditor,
                                         public juce::DragAndDropContainer,
                                         private juce::Timer
{
public:
    explicit CastingCouchAudioProcessorEditor(CastingCouchAudioProcessor&);
    ~CastingCouchAudioProcessorEditor() override;

    void paint(juce::Graphics&) override;
    void resized() override;
    void parentHierarchyChanged() override;

private:
    void timerCallback() override;
    void updateHarmonyInEngineAndBrowser();
    void chooseSampleFolder();
    void toggleMaximize();
    void setMasterBpmFromUI(double bpm);
    void showBpmInBox(double bpm);

    CastingCouchAudioProcessor& audioProcessor;
    StudioLookAndFeel studioLnf;

    // Master Header Controls
    juce::TextButton playStopBtn { "PLAY" };
    juce::ToggleButton hostSyncBtn { "Host Sync" };
    juce::ComboBox bpmBox; // editable: pick a common tempo or type one
    juce::ComboBox quantizeBox;
    juce::ComboBox rootKeyBox;
    juce::ComboBox scaleModeBox;
    juce::Slider masterGainSlider;
    juce::TextButton maximizeBtn { "Maximize" };
    bool isMaximized = false;
    bool hasInitialMaximized = false;
    juce::Rectangle<int> restoreBounds;

    // Library Bar Controls
    juce::TextButton folderBtn { "Folder..." };
    juce::TextButton scanBtn { "Scan" };
    juce::TextButton rescanBtn { "Rescan" };
    juce::TextButton loadStateBtn { "Load State..." };
    juce::TextButton saveStateBtn { "Save State..." };
    juce::TextButton clearStateBtn { "Clear State" };
    juce::ComboBox dragModeBox; // what dragging a sample out hands over: original file or rendered copy
    juce::Label statusLabel;

    BrowserComponent browserComponent;
    MixerComponent mixerComponent;

    std::unique_ptr<juce::FileChooser> folderChooser;
    std::unique_ptr<juce::FileChooser> stateChooser;

    void saveStateToFile();
    void loadStateFromFile();
    void clearState();

    // Remembers the folder last used to load/save a .ccstate file
    static juce::File getLastStateDirectory();
    static void setLastStateDirectory(const juce::File& dir);
    void updateUIFromProcessorState();
    void showHarmonyFromEngine();

    int lastHarmonyChangeCount = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(CastingCouchAudioProcessorEditor)
};

} // namespace castingcouch
