#pragma once

#include "SlotVoice.h"
#include <array>

namespace castingcouch
{

class MixerEngine
{
public:
    static constexpr int kNumSlots = 16;

    enum class QuantizeGrid
    {
        OneBar = 0,     // 4.0 beats
        QuarterNote,    // 1.0 beat
        Immediate       // Instant trigger
    };

    MixerEngine();
    ~MixerEngine();

    void prepareToPlay(double sampleRate, int maxBlockSize);
    void releaseResources();

    void processBlock(juce::AudioBuffer<float>& buffer,
                      juce::MidiBuffer& midiMessages,
                      juce::AudioPlayHead* playHead);

    // Load a sample into a slot (0..7) or preview voice (-1)
    bool loadSampleIntoSlot(int slotIndex, const SampleRecord& record);
    void clearSlot(int slotIndex);
    void clearAllSlots();

    // Recomputes autoSemitoneShift across all loaded slots when Target Key or Mode changes
    void setTargetHarmony(int rootPitchClass, ScaleMode mode);
    int getTargetRootPitchClass() const noexcept { return targetRoot.load(std::memory_order_relaxed); }
    ScaleMode getTargetScaleMode() const noexcept { return static_cast<ScaleMode>(targetMode.load(std::memory_order_relaxed)); }

    // Transport & Tempo controls
    void setLocalPlaying(bool playing) noexcept { localTransportPlaying.store(playing, std::memory_order_relaxed); }
    bool isLocalPlaying() const noexcept { return localTransportPlaying.load(std::memory_order_relaxed); }
    bool isEffectivelyPlaying() const noexcept { return effectivelyPlaying.load(std::memory_order_relaxed); }

    // When on, the local transport follows the host's: it starts when the host starts and stops when the host
    // stops, and can still be started by hand while the host is stopped. Off: it runs on its own (the default).
    void setStopWithHost(bool follow) noexcept { stopWithHost.store(follow, std::memory_order_relaxed); }

    void setHostSyncEnabled(bool sync) noexcept { hostSyncEnabled.store(sync, std::memory_order_relaxed); }
    bool isHostSyncEnabled() const noexcept { return hostSyncEnabled.load(std::memory_order_relaxed); }
    bool isHostCurrentlyProvidingTempo() const noexcept { return hostProvidingTempo.load(std::memory_order_relaxed); }

    void setMasterBpm(double bpm) noexcept { masterBpm.store(juce::jlimit(40.0, 240.0, bpm), std::memory_order_relaxed); }
    double getMasterBpm() const noexcept { return masterBpm.load(std::memory_order_relaxed); }

    void setMasterGainDb(float db) noexcept { masterGainDb.store(db, std::memory_order_relaxed); }
    float getMasterGainDb() const noexcept { return masterGainDb.load(std::memory_order_relaxed); }

    void setQuantizeGrid(QuantizeGrid grid) noexcept { quantizeGrid.store(static_cast<int>(grid), std::memory_order_relaxed); }
    QuantizeGrid getQuantizeGrid() const noexcept { return static_cast<QuantizeGrid>(quantizeGrid.load(std::memory_order_relaxed)); }

    double getCurrentBeatPosition() const noexcept { return currentBeatPosition.load(std::memory_order_relaxed); }
    float getMasterPeakLevel() const noexcept { return masterPeak.load(std::memory_order_relaxed); }

    SlotVoice& getSlot(int index) { return slots[static_cast<size_t>(juce::jlimit(0, kNumSlots - 1, index))]; }
    const SlotVoice& getSlot(int index) const { return slots[static_cast<size_t>(juce::jlimit(0, kNumSlots - 1, index))]; }
    SlotVoice& getPreviewVoice() { return previewVoice; }

    double getEngineSampleRate() const noexcept { return currentSampleRate; }

    // Finds the first empty slot (0..7), or cycles round-robin if all are full
    int getNextAvailableSlotIndex();

    // Dragging samples out of the app: false hands over the original file untouched,
    // true renders it at the current tempo, key and speed and hands over that copy.
    void setDragOutRendered(bool rendered) noexcept { dragOutRendered.store(rendered, std::memory_order_relaxed); }
    bool isDragOutRendered() const noexcept { return dragOutRendered.load(std::memory_order_relaxed); }

    // Decodes a sample as loading it into a slot does (message thread only)
    std::shared_ptr<LoadedAudioAsset> decodeAndResampleAsset(const SampleRecord& record);
    int computeAutoShiftForRecord(const SampleRecord& record) const;

private:
    void pruneRetiredAssets();

    double currentSampleRate = 44100.0;
    int currentMaxBlockSize = 1024;

    juce::AudioFormatManager formatManager;
    std::array<SlotVoice, kNumSlots> slots;
    SlotVoice previewVoice;

    // Retired assets pool so audio thread is guaranteed never to touch freed memory
    juce::CriticalSection assetGarbageLock;
    std::vector<std::shared_ptr<LoadedAudioAsset>> retiredAssets;

    std::atomic<int> targetRoot { 2 }; // D
    std::atomic<int> targetMode { static_cast<int>(ScaleMode::Minor) };

    std::atomic<bool> stopWithHost { false };
    bool hostWasPlaying = false;
    std::atomic<bool> hostSyncEnabled { true };
    std::atomic<bool> dragOutRendered { false };
    std::atomic<bool> hostProvidingTempo { false };
    std::atomic<bool> localTransportPlaying { true };
    std::atomic<bool> effectivelyPlaying { true };

    std::atomic<double> masterBpm { 100.0 };
    std::atomic<float> masterGainDb { 0.0f };
    std::atomic<int> quantizeGrid { static_cast<int>(QuantizeGrid::OneBar) };

    std::atomic<double> currentBeatPosition { 0.0 };
    std::atomic<float> masterPeak { 0.0f };

    double internalBeatAccum = 0.0;
    bool wasPlayingLastBlock = false;
    int roundRobinSlotIndex = 0;
};

} // namespace castingcouch
