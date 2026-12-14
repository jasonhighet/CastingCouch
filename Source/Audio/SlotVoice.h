#pragma once

#include "../Metadata/SampleMetadata.h"
#include "signalsmith-stretch.h"
#include <algorithm>
#include <atomic>
#include <memory>
#include <vector>

namespace castingcouch
{

// Which part of a sample a slot plays: all of it, or only its first or second half
enum class LoopRegion
{
    Whole = 0,
    FirstHalf,
    SecondHalf
};

// The frames and beats of an asset that a loop region covers
struct RegionSpan
{
    int startFrame = 0;
    int numFrames = 0;
    double numBeats = 0.0;
};

struct LoadedAudioAsset
{
    SampleRecord metadata;
    juce::AudioBuffer<float> stereoBuffer; // Always 2 channels, resampled to engine sampleRate
    double assetSampleRate = 44100.0;
    double sourceBpm = 120.0;
    double numBeats = 4.0;

    RegionSpan getRegion(LoopRegion region) const noexcept
    {
        const int total = stereoBuffer.getNumSamples();
        const int half = total / 2;
        switch (region)
        {
            case LoopRegion::FirstHalf:  return { 0, std::max(1, half), numBeats * 0.5 };
            case LoopRegion::SecondHalf: return { half, std::max(1, total - half), numBeats * 0.5 };
            case LoopRegion::Whole:      break;
        }
        return { 0, total, numBeats };
    }
};

class SlotVoice
{
public:
    SlotVoice();
    ~SlotVoice() = default;

    void prepare(double sampleRate, int maxBlockSize);
    void reset();

    // Called from background loader / UI thread; old asset is returned so caller can free it off-thread
    std::shared_ptr<LoadedAudioAsset> setLoadedAsset(std::shared_ptr<LoadedAudioAsset> newAsset,
                                                     int autoSemitoneShift);
    std::shared_ptr<LoadedAudioAsset> clearAsset();
    std::shared_ptr<LoadedAudioAsset> getCurrentAssetUI() const { return currentAssetUI; }

    // Real-time audio thread rendering (lock-free, allocation-free)
    void renderNextBlock(juce::AudioBuffer<float>& mixBuffer,
                         int startSample,
                         int numSamples,
                         double targetBpm,
                         double masterBeatPosition,
                         bool transportJustStarted,
                         bool quantizeBoundaryHit,
                         bool anySoloActive);

    // Parameter setters (atomic, safe from any thread)
    void setGainDb(float db) noexcept { gainDb.store(db, std::memory_order_relaxed); }
    float getGainDb() const noexcept { return gainDb.load(std::memory_order_relaxed); }

    void setPan(float p) noexcept { pan.store(juce::jlimit(-1.0f, 1.0f, p), std::memory_order_relaxed); }
    float getPan() const noexcept { return pan.load(std::memory_order_relaxed); }

    void setMuted(bool m) noexcept { muted.store(m, std::memory_order_relaxed); }
    bool isMuted() const noexcept { return muted.load(std::memory_order_relaxed); }

    void setSoloed(bool s) noexcept { soloed.store(s, std::memory_order_relaxed); }
    bool isSoloed() const noexcept { return soloed.load(std::memory_order_relaxed); }

    void setWarpEnabled(bool w) noexcept { warpEnabled.store(w, std::memory_order_relaxed); }
    bool isWarpEnabled() const noexcept { return warpEnabled.load(std::memory_order_relaxed); }

    void setAutoSemitoneShift(int st) noexcept { autoSemitones.store(st, std::memory_order_relaxed); }
    int getAutoSemitoneShift() const noexcept { return autoSemitones.load(std::memory_order_relaxed); }

    void setManualSemitoneOffset(int st) noexcept { manualSemitones.store(juce::jlimit(-24, 24, st), std::memory_order_relaxed); }
    int getManualSemitoneOffset() const noexcept { return manualSemitones.load(std::memory_order_relaxed); }

    int getTotalSemitoneShift() const noexcept
    {
        return autoSemitones.load(std::memory_order_relaxed) +
               manualSemitones.load(std::memory_order_relaxed);
    }

    // Speed multiplier: 0.5 (half-time), 1.0 (normal), 2.0 (double-time)
    void setSpeedMultiplier(float mult) noexcept { speedMultiplier.store(mult, std::memory_order_relaxed); }
    float getSpeedMultiplier() const noexcept { return speedMultiplier.load(std::memory_order_relaxed); }

    // Part of the sample the slot plays (and exports); dragging out always hands over the whole sample
    void setLoopRegion(LoopRegion r) noexcept { loopRegion.store(static_cast<int>(r), std::memory_order_relaxed); }
    LoopRegion getLoopRegion() const noexcept { return static_cast<LoopRegion>(loopRegion.load(std::memory_order_relaxed)); }

    // Trigger one-shot or queue quantized slot launch
    void triggerFromStart() noexcept { triggerPending.store(true, std::memory_order_relaxed); }

    // Telemetry for UI
    float getNormalizedPlayhead() const noexcept { return normalizedPlayhead.load(std::memory_order_relaxed); }
    float getPeakLevel() const noexcept { return peakLevel.load(std::memory_order_relaxed); }
    bool isEmpty() const noexcept { return activeAssetPtr.load(std::memory_order_acquire) == nullptr; }

private:
    double hostSampleRate = 44100.0;
    int maxBlockFrames = 2048;

    signalsmith::stretch::SignalsmithStretch<float> stretcher;
    juce::AudioBuffer<float> stretchInputScratch;
    juce::AudioBuffer<float> stretchOutputScratch;

    double fractionalReadPos = 0.0;
    bool oneShotPlaying = false;
    bool wasAudible = true;
    float lastAppliedSemitones = -999.0f;

    // Atomic pointer read by the audio thread; lifetime owned by currentAssetUI + retired pool on UI thread
    std::atomic<LoadedAudioAsset*> activeAssetPtr { nullptr };
    std::shared_ptr<LoadedAudioAsset> currentAssetUI;

    std::atomic<float> gainDb { 0.0f };
    std::atomic<float> pan { 0.0f };
    std::atomic<bool> muted { false };
    std::atomic<bool> soloed { false };
    std::atomic<bool> warpEnabled { true };
    std::atomic<int> autoSemitones { 0 };
    std::atomic<int> manualSemitones { 0 };
    std::atomic<float> speedMultiplier { 1.0f };
    std::atomic<int> loopRegion { static_cast<int>(LoopRegion::Whole) };
    std::atomic<bool> triggerPending { false };

    std::atomic<float> normalizedPlayhead { 0.0f };
    std::atomic<float> peakLevel { 0.0f };
};

} // namespace castingcouch
