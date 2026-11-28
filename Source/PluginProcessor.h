#pragma once

#include <JuceHeader.h>
#include "Database/SampleDatabase.h"
#include "Database/LibraryScanner.h"
#include "Audio/MixerEngine.h"
#include "Audio/StemSeparator.h"

namespace castingcouch
{

class CastingCouchAudioProcessor : public juce::AudioProcessor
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

private:
    SampleDatabase sampleDatabase;
    LibraryScanner libraryScanner;
    MixerEngine mixerEngine;
    StemSeparator stemSeparator;

    juce::File sampleLibraryFolder;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(CastingCouchAudioProcessor)
};

} // namespace castingcouch
