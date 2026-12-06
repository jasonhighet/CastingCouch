#pragma once

#include <JuceHeader.h>
#include "Database/SampleDatabase.h"
#include "Database/LibraryScanner.h"
#include "Audio/MixerEngine.h"
#include "Audio/StemSeparator.h"

namespace castingcouch
{

class CastingCouchAudioProcessor : public juce::AudioProcessor,
                                   private juce::AudioProcessorParameter::Listener,
                                   private juce::AsyncUpdater
{
public:
    CastingCouchAudioProcessor();
    ~CastingCouchAudioProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;

    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override;

    const juce::String getName() const override;

    bool acceptsMidi() const override;
    bool producesMidi() const override;
    bool isMidiEffect() const override;
    double getTailLengthSeconds() const override;

    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int index, const juce::String& newName) override;

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // Resets slots, slot params (gain/pan/mute/solo/pitch/speed), and master settings to defaults
    void resetState();

    SampleDatabase& getDatabase() { return sampleDatabase; }
    LibraryScanner& getScanner() { return libraryScanner; }
    MixerEngine& getMixer() { return mixerEngine; }
    StemSeparator& getStemSeparator() { return stemSeparator; }

    void separateStemToNextSlot(const SampleRecord& source,
                                StemOption option,
                                std::function<void(bool ok, const juce::String& error)> onUiDone = nullptr);

    juce::File getSampleLibraryFolder() const { return sampleLibraryFolder; }
    void setSampleLibraryFolder(const juce::File& folder, bool forceReindex = false);

    // Scans the library folder for new and changed files (not a full reindex)
    void scanLibraryForChanges();

    // The library is scanned on start-up only in the standalone app; a plug-in scans when asked
    bool scansLibraryOnStartup() const { return wrapperType == wrapperType_Standalone; }

    // Target key from the UI: sets the Key and Mode parameters (so the host sees them) and applies them.
    // rootPitchClass -1 means any key.
    void setTargetHarmonyFromUI(int rootPitchClass, ScaleMode mode);

    // Goes up each time the target key changes, from the host or the UI, so the editor can follow it
    int getHarmonyChangeCount() const noexcept { return harmonyChangeCount.load(std::memory_order_relaxed); }

    // Host parameters, in this order (VST2 indices 0 and 1):
    //   Key:  "Any", "C", "C#", ... "B"  (normalised value = choice / 12; Any = 0, C = 1/12, B = 1)
    //   Mode: "Minor", "Major"            (normalised value 0 = minor, 1 = major)
    static constexpr int kKeyParamIndex = 0;
    static constexpr int kModeParamIndex = 1;

private:
    void parameterValueChanged(int parameterIndex, float newValue) override;
    void parameterGestureChanged(int, bool) override {}
    void handleAsyncUpdate() override;
    void applyHarmony(int rootPitchClass, ScaleMode mode);
    void setHarmonyParameters(int rootPitchClass, ScaleMode mode);
    static bool isHostedByShuffler();

    juce::AudioParameterChoice* keyParam = nullptr;
    juce::AudioParameterChoice* modeParam = nullptr;
    std::atomic<int> harmonyChangeCount { 0 };

    SampleDatabase sampleDatabase;
    LibraryScanner libraryScanner;
    MixerEngine mixerEngine;
    StemSeparator stemSeparator;

    juce::File sampleLibraryFolder;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(CastingCouchAudioProcessor)
};

} // namespace castingcouch
