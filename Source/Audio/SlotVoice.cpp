#include "SlotVoice.h"
#include <cmath>
#include <algorithm>
#include <cstring>

namespace castingcouch
{

SlotVoice::SlotVoice() = default;

void SlotVoice::prepare(double sampleRate, int maxBlockSize)
{
    hostSampleRate = (sampleRate > 0.0) ? sampleRate : 44100.0;
    maxBlockFrames = std::max(512, maxBlockSize);

    // PresetDefault configures Signalsmith Stretch for high-quality polyphonic musical stretching
    stretcher.presetCheaper(2, static_cast<float>(hostSampleRate));
    lastAppliedSemitones = -999.0f;

    // Pre-allocate scratch buffers up to 4x maxBlockFrames (supports up to 4x time compression without allocation)
    stretchInputScratch.setSize(2, maxBlockFrames * 4 + 64, false, true, false);
    stretchOutputScratch.setSize(2, maxBlockFrames + 64, false, true, false);
}

void SlotVoice::reset()
{
    stretcher.reset();
    fractionalReadPos = 0.0;
    oneShotPlaying = false;
    peakLevel.store(0.0f, std::memory_order_relaxed);
}

std::shared_ptr<LoadedAudioAsset> SlotVoice::setLoadedAsset(
    std::shared_ptr<LoadedAudioAsset> newAsset,
    int autoSemitoneShift)
{
    auto oldAsset = std::move(currentAssetUI);
    currentAssetUI = std::move(newAsset);

    autoSemitones.store(autoSemitoneShift, std::memory_order_relaxed);
    manualSemitones.store(0, std::memory_order_relaxed);
    speedMultiplier.store(1.0f, std::memory_order_relaxed);
    loopRegion.store(static_cast<int>(LoopRegion::Whole), std::memory_order_relaxed);

    if (currentAssetUI != nullptr)
    {
        bool shouldWarp = (currentAssetUI->metadata.sampleType == SampleType::Loop) &&
                          currentAssetUI->metadata.bpm.has_value();
        warpEnabled.store(shouldWarp, std::memory_order_relaxed);
        triggerPending.store(true, std::memory_order_relaxed);
        activeAssetPtr.store(currentAssetUI.get(), std::memory_order_release);
    }
    else
    {
        activeAssetPtr.store(nullptr, std::memory_order_release);
        normalizedPlayhead.store(0.0f, std::memory_order_relaxed);
        peakLevel.store(0.0f, std::memory_order_relaxed);
    }

    return oldAsset;
}

std::shared_ptr<LoadedAudioAsset> SlotVoice::clearAsset()
{
    activeAssetPtr.store(nullptr, std::memory_order_release);
    normalizedPlayhead.store(0.0f, std::memory_order_relaxed);
    peakLevel.store(0.0f, std::memory_order_relaxed);
    return std::move(currentAssetUI);
}

void SlotVoice::renderNextBlock(juce::AudioBuffer<float>& mixBuffer,
                                int startSample,
                                int numSamples,
                                double targetBpm,
                                double masterBeatPosition,
                                bool transportJustStarted,
                                bool quantizeBoundaryHit,
                                bool anySoloActive)
{
    LoadedAudioAsset* asset = activeAssetPtr.load(std::memory_order_acquire);
    if (asset == nullptr || numSamples <= 0)
    {
        peakLevel.store(0.0f, std::memory_order_relaxed);
        return;
    }

    const int totalAssetFrames = asset->stereoBuffer.getNumSamples();
    if (totalAssetFrames <= 0)
        return;

    const double framesD = static_cast<double>(totalAssetFrames);
    const bool isLoop = (asset->metadata.sampleType == SampleType::Loop);
    const bool warp = warpEnabled.load(std::memory_order_relaxed);
    const double speedMult = static_cast<double>(speedMultiplier.load(std::memory_order_relaxed));

    // The part of the sample being played; read positions below are relative to its start
    const RegionSpan region = asset->getRegion(getLoopRegion());
    const int regionStart = region.startFrame;
    const int regionFrames = region.numFrames;
    const double regionFramesD = static_cast<double>(regionFrames);
    auto toPlayhead = [&](double posInRegion)
    {
        return juce::jlimit(0.0f, 1.0f, static_cast<float>((regionStart + posInRegion) / framesD));
    };

    // Beat-locked: warped loops derive their read position directly from the master beat grid,
    // so they start in phase with whatever is already playing and can never drift.
    const bool beatLocked = isLoop && warp && targetBpm > 20.0 && region.numBeats > 0.0;

    // Trigger handling: beat-locked loops start immediately (already phase aligned);
    // free-running loops wait for the quantize boundary; one-shots fire immediately.
    if (triggerPending.load(std::memory_order_relaxed))
    {
        if (beatLocked || !isLoop || transportJustStarted || quantizeBoundaryHit)
        {
            triggerPending.store(false, std::memory_order_relaxed);
            fractionalReadPos = 0.0;
            oneShotPlaying = true;
            stretcher.reset();
        }
        else
        {
            peakLevel.store(0.0f, std::memory_order_relaxed);
            return; // waiting for the next quantize boundary
        }
    }
    else if (transportJustStarted)
    {
        fractionalReadPos = 0.0;
        oneShotPlaying = true;
        stretcher.reset();
    }

    if (!isLoop && !oneShotPlaying)
    {
        peakLevel.store(0.0f, std::memory_order_relaxed);
        return;
    }

    // Skip DSP completely when muted or another slot is soloed (saves ~100% CPU on silent slots)
    const bool audible = !muted.load(std::memory_order_relaxed) &&
                         (!anySoloActive || soloed.load(std::memory_order_relaxed));
    if (!audible)
    {
        wasAudible = false;
        peakLevel.store(0.0f, std::memory_order_relaxed);
        if (beatLocked)
        {
            double phase = std::fmod(masterBeatPosition * speedMult, region.numBeats);
            if (phase < 0.0)
                phase += region.numBeats;
            normalizedPlayhead.store(toPlayhead(phase / region.numBeats * regionFramesD), std::memory_order_relaxed);
        }
        return;
    }

    if (!wasAudible)
    {
        stretcher.reset();
        wasAudible = true;
    }

    // Update pitch transposition in Signalsmith Stretch
    const float totalSemi = static_cast<float>(getTotalSemitoneShift());
    if (std::abs(totalSemi - lastAppliedSemitones) > 0.001f)
    {
        stretcher.setTransposeSemitones(totalSemi);
        lastAppliedSemitones = totalSemi;
    }

    const float* srcL = asset->stereoBuffer.getReadPointer(0);
    const float* srcR = asset->stereoBuffer.getNumChannels() > 1 ? asset->stereoBuffer.getReadPointer(1) : srcL;
    float* inL = stretchInputScratch.getWritePointer(0);
    float* inR = stretchInputScratch.getWritePointer(1);
    const int maxIn = stretchInputScratch.getNumSamples();
    const int safeOutSamples = std::min(numSamples, stretchOutputScratch.getNumSamples());

    int intInputSamples = 0;
    bool useStretcher = true;

    if (beatLocked)
    {
        const double framesPerBeat = framesD / asset->numBeats;
        const double beatsPerSample = (targetBpm / 60.0) / hostSampleRate;
        const double inPerOut = beatsPerSample * speedMult * framesPerBeat; // input frames per output frame

        // Compensate stretcher latency: feed input slightly ahead so what we hear lands on the beat
        const double latencyIn = static_cast<double>(stretcher.inputLatency()) +
                                 static_cast<double>(stretcher.outputLatency()) * inPerOut;

        const double loopBeat = masterBeatPosition * speedMult;
        const double startPos = loopBeat * framesPerBeat + latencyIn;
        const double endPos = startPos + static_cast<double>(safeOutSamples) * inPerOut;

        const int64_t startIdx = static_cast<int64_t>(std::floor(startPos));
        intInputSamples = juce::jlimit(1, maxIn, static_cast<int>(static_cast<int64_t>(std::floor(endPos)) - startIdx));

        for (int i = 0; i < intInputSamples; ++i)
        {
            int64_t idx = (startIdx + i) % regionFrames;
            if (idx < 0)
                idx += regionFrames;
            idx += regionStart;
            inL[i] = srcL[idx];
            inR[i] = srcR[idx];
        }

        double phase = std::fmod(loopBeat, region.numBeats);
        if (phase < 0.0)
            phase += region.numBeats;
        normalizedPlayhead.store(toPlayhead(phase / region.numBeats * regionFramesD), std::memory_order_relaxed);
    }
    else
    {
        // Free-running (unwarped loops, one-shots)
        double timeRatio = 1.0;
        if (warp && asset->sourceBpm > 20.0 && targetBpm > 20.0)
            timeRatio = juce::jlimit(0.25, 4.0, (targetBpm / asset->sourceBpm) * speedMult);

        const double nextReadPos = fractionalReadPos + static_cast<double>(safeOutSamples) * timeRatio;
        intInputSamples = static_cast<int>(std::floor(nextReadPos)) - static_cast<int>(std::floor(fractionalReadPos));
        intInputSamples = juce::jlimit(1, maxIn, intInputSamples);

        const int readIndex = static_cast<int>(std::floor(fractionalReadPos));
        for (int i = 0; i < intInputSamples; ++i)
        {
            int idx = readIndex + i;
            if (isLoop)
            {
                idx = ((idx % regionFrames) + regionFrames) % regionFrames;
                inL[i] = srcL[regionStart + idx];
                inR[i] = srcR[regionStart + idx];
            }
            else if (idx >= 0 && idx < regionFrames)
            {
                inL[i] = srcL[regionStart + idx];
                inR[i] = srcR[regionStart + idx];
            }
            else
            {
                inL[i] = 0.0f;
                inR[i] = 0.0f;
                oneShotPlaying = false;
            }
        }

        fractionalReadPos = nextReadPos;
        if (isLoop && fractionalReadPos >= regionFramesD)
            fractionalReadPos = std::fmod(fractionalReadPos, regionFramesD);

        normalizedPlayhead.store(toPlayhead(std::min(fractionalReadPos, regionFramesD)), std::memory_order_relaxed);

        useStretcher = !(std::abs(totalSemi) < 0.001f && std::abs(timeRatio - 1.0) < 0.001 &&
                         intInputSamples == safeOutSamples);
    }

    float* outPtrs[2] = { stretchOutputScratch.getWritePointer(0), stretchOutputScratch.getWritePointer(1) };
    const float* inPtrs[2] = { inL, inR };

    if (useStretcher)
    {
        stretcher.process(inPtrs, intInputSamples, outPtrs, safeOutSamples);
    }
    else
    {
        std::memcpy(outPtrs[0], inL, sizeof(float) * static_cast<size_t>(safeOutSamples));
        std::memcpy(outPtrs[1], inR, sizeof(float) * static_cast<size_t>(safeOutSamples));
    }



    const float linearGain = juce::Decibels::decibelsToGain(gainDb.load(std::memory_order_relaxed), -60.0f);
    const float panVal = pan.load(std::memory_order_relaxed);
    const float angle = (panVal + 1.0f) * (juce::MathConstants<float>::pi * 0.25f);
    const float gainL = linearGain * std::cos(angle) * 1.41421356f;
    const float gainR = linearGain * std::sin(angle) * 1.41421356f;

    float* mixL = mixBuffer.getWritePointer(0, startSample);
    float* mixR = mixBuffer.getNumChannels() > 1 ? mixBuffer.getWritePointer(1, startSample) : mixL;

    float blockPeak = 0.0f;
    for (int i = 0; i < safeOutSamples; ++i)
    {
        float sL = outPtrs[0][i] * gainL;
        float sR = outPtrs[1][i] * gainR;
        mixL[i] += sL;
        mixR[i] += sR;
        blockPeak = std::max(blockPeak, std::max(std::abs(sL), std::abs(sR)));
    }

    float prevPeak = peakLevel.load(std::memory_order_relaxed);
    peakLevel.store((blockPeak > prevPeak) ? blockPeak : (prevPeak * 0.85f), std::memory_order_relaxed);
}

} // namespace castingcouch
