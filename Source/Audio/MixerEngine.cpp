#include "MixerEngine.h"
#include <cmath>
#include <algorithm>

namespace castingcouch
{

MixerEngine::MixerEngine()
{
    formatManager.registerBasicFormats();
    previewVoice.setGainDb(-2.0f);
}

MixerEngine::~MixerEngine()
{
    clearAllSlots();
    retiredAssets.clear();
}

void MixerEngine::prepareToPlay(double sampleRate, int maxBlockSize)
{
    currentSampleRate = (sampleRate > 0.0) ? sampleRate : 44100.0;
    currentMaxBlockSize = std::max(512, maxBlockSize);

    for (auto& slot : slots)
        slot.prepare(currentSampleRate, currentMaxBlockSize);

    previewVoice.prepare(currentSampleRate, currentMaxBlockSize);
    wasPlayingLastBlock = false;
}

void MixerEngine::releaseResources()
{
    for (auto& slot : slots)
        slot.reset();
    previewVoice.reset();
}

void MixerEngine::processBlock(juce::AudioBuffer<float>& buffer,
                               juce::MidiBuffer& midiMessages,
                               juce::AudioPlayHead* playHead)
{
    juce::ScopedNoDenormals noDenormals;

    const int numSamples = buffer.getNumSamples();
    if (numSamples <= 0)
        return;

    buffer.clear();

    // Handle MIDI note triggers (MIDI notes 36..43 = C1..G1 trigger slots 0..7)
    for (const auto metadata : midiMessages)
    {
        const auto msg = metadata.getMessage();
        if (msg.isNoteOn())
        {
            int note = msg.getNoteNumber();
            if (note >= 36 && note < 36 + kNumSlots)
                slots[static_cast<size_t>(note - 36)].triggerFromStart();
            else if (note >= 60 && note < 60 + kNumSlots)
                slots[static_cast<size_t>(note - 60)].triggerFromStart();
        }
    }

    // Query Host PlayHead (PRD Section 2 & 5.2)
    bool hostIsPlaying = false;
    bool gotHostTempo = false;
    bool gotHostBeat = false;
    double activeBpm = masterBpm.load(std::memory_order_relaxed);
    double blockStartBeat = internalBeatAccum;

    if (playHead != nullptr && hostSyncEnabled.load(std::memory_order_relaxed))
    {
        if (const auto posInfo = playHead->getPosition())
        {
            if (auto bpmOpt = posInfo->getBpm())
            {
                if (*bpmOpt >= 30.0 && *bpmOpt <= 300.0)
                {
                    activeBpm = *bpmOpt;
                    masterBpm.store(activeBpm, std::memory_order_relaxed);
                    gotHostTempo = true;
                }
            }

            hostIsPlaying = posInfo->getIsPlaying();
            if (hostIsPlaying)
            {
                if (auto ppqOpt = posInfo->getPpqPosition())
                {
                    blockStartBeat = *ppqOpt;
                    internalBeatAccum = blockStartBeat;
                    gotHostBeat = true;
                }
            }
        }
    }

    hostProvidingTempo.store(gotHostTempo, std::memory_order_relaxed);

    if (stopWithHost.load(std::memory_order_relaxed) && hostIsPlaying != hostWasPlaying)
        localTransportPlaying.store(hostIsPlaying, std::memory_order_relaxed);
    hostWasPlaying = hostIsPlaying;

    // PRD Section 5.2: Independent Audition Mode enables stack auditioning even when host DAW is paused
    const bool localPlay = localTransportPlaying.load(std::memory_order_relaxed);
    const bool shouldPlay = hostIsPlaying || localPlay;
    effectivelyPlaying.store(shouldPlay, std::memory_order_relaxed);

    if (!shouldPlay)
    {
        wasPlayingLastBlock = false;
        masterPeak.store(0.0f, std::memory_order_relaxed);
        for (auto& slot : slots)
            slot.reset();
        previewVoice.reset();
        return;
    }

    const bool transportJustStarted = !wasPlayingLastBlock;
    wasPlayingLastBlock = true;

    const double beatsPerSample = (activeBpm / 60.0) / currentSampleRate;
    const double blockEndBeat = blockStartBeat + static_cast<double>(numSamples) * beatsPerSample;

    // Determine if a quantization boundary (1 Bar = 4 beats, or 1/4 Note = 1 beat) occurs in this block
    bool quantizeHit = false;
    const auto qGrid = getQuantizeGrid();
    if (qGrid == QuantizeGrid::Immediate)
    {
        quantizeHit = true;
    }
    else
    {
        double gridBeats = (qGrid == QuantizeGrid::OneBar) ? 4.0 : 1.0;
        double startGridIdx = std::floor(blockStartBeat / gridBeats);
        double endGridIdx = std::floor(blockEndBeat / gridBeats);
        if (endGridIdx > startGridIdx || std::fmod(std::abs(blockStartBeat), gridBeats) < 0.005)
            quantizeHit = true;
    }

    currentBeatPosition.store(blockStartBeat, std::memory_order_relaxed);
    // Count beats ourselves unless the host gave this block's position (a host can play without sending one)
    if (!gotHostBeat)
        internalBeatAccum = blockEndBeat;

    // Check if any slot has Solo active
    bool anySolo = false;
    for (const auto& slot : slots)
    {
        if (!slot.isEmpty() && slot.isSoloed())
        {
            anySolo = true;
            break;
        }
    }

    // Render all 8 slots
    for (auto& slot : slots)
    {
        slot.renderNextBlock(buffer,
                             0,
                             numSamples,
                             activeBpm,
                             blockStartBeat,
                             transportJustStarted,
                             quantizeHit,
                             anySolo);
    }

    // Render preview voice if active (and no slot soloed)
    if (!anySolo && !previewVoice.isEmpty())
    {
        previewVoice.renderNextBlock(buffer,
                                     0,
                                     numSamples,
                                     activeBpm,
                                     blockStartBeat,
                                     transportJustStarted,
                                     true,
                                     false);
    }

    // Master gain and soft-clipping protection
    const float masterGain = juce::Decibels::decibelsToGain(masterGainDb.load(std::memory_order_relaxed), -60.0f);
    float peak = 0.0f;

    for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
    {
        float* ptr = buffer.getWritePointer(ch);
        for (int i = 0; i < numSamples; ++i)
        {
            float v = ptr[i] * masterGain;
            // Gentle tanh saturation above 0.95 to prevent digital overs when stacking 8 loops
            if (std::abs(v) > 0.95f)
                v = std::tanh(v);
            ptr[i] = v;
            peak = std::max(peak, std::abs(v));
        }
    }

    float prevMasterPeak = masterPeak.load(std::memory_order_relaxed);
    masterPeak.store(peak > prevMasterPeak ? peak : prevMasterPeak * 0.85f, std::memory_order_relaxed);
}

std::shared_ptr<LoadedAudioAsset> MixerEngine::decodeAndResampleAsset(const SampleRecord& record)
{
    juce::File file(record.filePath);
    if (!file.existsAsFile())
        return nullptr;

    std::unique_ptr<juce::AudioFormatReader> reader(formatManager.createReaderFor(file));
    if (reader == nullptr || reader->lengthInSamples <= 0 || reader->sampleRate <= 0.0)
        return nullptr;

    // Cap single-slot RAM load to 90 seconds to protect memory on giant DJ mixes
    const int64_t maxSourceSamples = static_cast<int64_t>(reader->sampleRate * 90.0);
    const int numSourceSamples = static_cast<int>(std::min<int64_t>(reader->lengthInSamples, maxSourceSamples));

    juce::AudioBuffer<float> rawBuffer(2, numSourceSamples);
    reader->read(&rawBuffer, 0, numSourceSamples, 0, true, reader->numChannels > 1);
    if (reader->numChannels == 1)
        rawBuffer.copyFrom(1, 0, rawBuffer, 0, 0, numSourceSamples);

    auto asset = std::make_shared<LoadedAudioAsset>();
    asset->metadata = record;
    asset->assetSampleRate = currentSampleRate;

    // Resample to engine sampleRate if needed so real-time Signalsmith Stretch operates at native rate
    if (std::abs(reader->sampleRate - currentSampleRate) > 1.0)
    {
        const double ratio = reader->sampleRate / currentSampleRate;
        const int resampledLen = std::max(1, static_cast<int>(std::ceil(static_cast<double>(numSourceSamples) / ratio)));
        asset->stereoBuffer.setSize(2, resampledLen);

        for (int ch = 0; ch < 2; ++ch)
        {
            juce::LagrangeInterpolator resampler;
            resampler.reset();
            resampler.process(ratio,
                              rawBuffer.getReadPointer(ch),
                              asset->stereoBuffer.getWritePointer(ch),
                              resampledLen);
        }
    }
    else
    {
        asset->stereoBuffer = std::move(rawBuffer);
    }

    // Use the listed (halved/doubled) BPM as the sample's tempo, so it plays unstretched
    // when the master matches the number shown in the browser.
    double srcBpm = record.bpm.value_or(120.0);
    if (srcBpm < 30.0 || srcBpm > 260.0)
        srcBpm = 120.0;
    srcBpm = BpmUtils::normalise(srcBpm);
    asset->sourceBpm = srcBpm;

    double durSec = static_cast<double>(asset->stereoBuffer.getNumSamples()) / currentSampleRate;
    double rawBeats = (durSec * srcBpm) / 60.0;

    // Snap loop length to whole bars (multiples of 4 beats) when close, so loops phase-lock on bar lines
    double numBeats = std::max(1.0, std::round(rawBeats));
    if (rawBeats >= 3.0)
    {
        double barBeats = std::max(4.0, std::round(rawBeats / 4.0) * 4.0);
        if (std::abs(barBeats - rawBeats) / rawBeats < 0.06)
            numBeats = barBeats;
    }
    asset->numBeats = numBeats;

    // Effective tempo implied by the snapped length (keeps playback & bounce exactly on the grid)
    if (record.bpm.has_value() && durSec > 0.0)
        asset->sourceBpm = (numBeats * 60.0) / durSec;

    return asset;
}

int MixerEngine::computeAutoShiftForRecord(const SampleRecord& record) const
{
    // Root-to-root transposition (parallel major/minor share the same root -> no shift)
    if (!record.rootPitchClass.has_value())
        return 0;

    int root = targetRoot.load(std::memory_order_relaxed);
    if (root < 0)
        return 0;

    return PitchUtils::minimalSemitoneDistance(root, *record.rootPitchClass);
}

bool MixerEngine::loadSampleIntoSlot(int slotIndex, const SampleRecord& record)
{
    auto asset = decodeAndResampleAsset(record);
    if (asset == nullptr)
        return false;

    int autoShift = computeAutoShiftForRecord(record);

    pruneRetiredAssets();

    if (slotIndex < 0)
    {
        auto old = previewVoice.setLoadedAsset(std::move(asset), autoShift);
        if (old != nullptr)
        {
            const juce::ScopedLock sl(assetGarbageLock);
            retiredAssets.push_back(std::move(old));
        }
        return true;
    }

    int idx = juce::jlimit(0, kNumSlots - 1, slotIndex);
    auto old = slots[static_cast<size_t>(idx)].setLoadedAsset(std::move(asset), autoShift);
    if (old != nullptr)
    {
        const juce::ScopedLock sl(assetGarbageLock);
        retiredAssets.push_back(std::move(old));
    }
    return true;
}

void MixerEngine::clearSlot(int slotIndex)
{
    pruneRetiredAssets();

    if (slotIndex < 0)
    {
        auto old = previewVoice.clearAsset();
        if (old != nullptr)
        {
            const juce::ScopedLock sl(assetGarbageLock);
            retiredAssets.push_back(std::move(old));
        }
        return;
    }

    int idx = juce::jlimit(0, kNumSlots - 1, slotIndex);
    auto old = slots[static_cast<size_t>(idx)].clearAsset();
    if (old != nullptr)
    {
        const juce::ScopedLock sl(assetGarbageLock);
        retiredAssets.push_back(std::move(old));
    }
}

void MixerEngine::clearAllSlots()
{
    for (int i = 0; i < kNumSlots; ++i)
        clearSlot(i);
    clearSlot(-1);
}

void MixerEngine::setTargetHarmony(int rootPitchClass, ScaleMode mode)
{
    targetRoot.store(rootPitchClass < 0 ? -1 : (((rootPitchClass % 12) + 12) % 12), std::memory_order_relaxed);
    targetMode.store(static_cast<int>(mode), std::memory_order_relaxed);

    for (auto& slot : slots)
    {
        auto asset = slot.getCurrentAssetUI();
        if (asset != nullptr)
            slot.setAutoSemitoneShift(computeAutoShiftForRecord(asset->metadata));
    }

    if (auto prevAsset = previewVoice.getCurrentAssetUI())
        previewVoice.setAutoSemitoneShift(computeAutoShiftForRecord(prevAsset->metadata));
}

int MixerEngine::getNextAvailableSlotIndex()
{
    for (int i = 0; i < kNumSlots; ++i)
    {
        if (slots[static_cast<size_t>(i)].isEmpty())
            return i;
    }
    int idx = roundRobinSlotIndex;
    roundRobinSlotIndex = (roundRobinSlotIndex + 1) % kNumSlots;
    return idx;
}

void MixerEngine::pruneRetiredAssets()
{
    const juce::ScopedLock sl(assetGarbageLock);
    if (retiredAssets.size() > 16)
        retiredAssets.erase(retiredAssets.begin(), retiredAssets.begin() + 8);
}

} // namespace castingcouch
