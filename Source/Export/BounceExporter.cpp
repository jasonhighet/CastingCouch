#include "BounceExporter.h"
#include <cmath>
#include <algorithm>

namespace castingcouch
{

juce::File BounceExporter::getBounceDirectory()
{
    auto appData = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory);
    auto bounceDir = appData.getChildFile("CastingCouch").getChildFile("Bounces");
    bounceDir.createDirectory();
    return bounceDir;
}

bool BounceExporter::writeBufferToWavFile(const juce::AudioBuffer<float>& buffer,
                                          double sampleRate,
                                          const juce::File& targetFile)
{
    if (targetFile.existsAsFile())
        targetFile.deleteFile();

    std::unique_ptr<juce::FileOutputStream> outStream(targetFile.createOutputStream());
    if (outStream == nullptr || !outStream->openedOk())
        return false;

    juce::WavAudioFormat wavFormat;
    std::unique_ptr<juce::AudioFormatWriter> writer(
        wavFormat.createWriterFor(outStream.get(),
                                  sampleRate,
                                  static_cast<unsigned int>(buffer.getNumChannels()),
                                  24,
                                  {},
                                  0));

    if (writer == nullptr)
        return false;

    outStream.release(); // writer now owns outStream
    return writer->writeFromAudioSampleBuffer(buffer, 0, buffer.getNumSamples());
}

static void renderBufferThroughStretcher(const juce::AudioBuffer<float>& srcBuffer,
                                         double sampleRate,
                                         double timeRatio,
                                         int semitoneShift,
                                         bool loopWrap,
                                         juce::AudioBuffer<float>& outBuffer)
{
    const int srcFrames = srcBuffer.getNumSamples();
    if (srcFrames <= 0)
        return;

    const int outFrames = std::max(1, static_cast<int>(std::round(static_cast<double>(srcFrames) / timeRatio)));
    outBuffer.setSize(2, outFrames);
    outBuffer.clear();

    const float* srcL = srcBuffer.getReadPointer(0);
    const float* srcR = srcBuffer.getNumChannels() > 1 ? srcBuffer.getReadPointer(1) : srcL;

    if (semitoneShift == 0 && std::abs(timeRatio - 1.0) < 0.0005 && srcFrames == outFrames)
    {
        outBuffer.copyFrom(0, 0, srcL, outFrames);
        outBuffer.copyFrom(1, 0, srcR, outFrames);
        return;
    }

    signalsmith::stretch::SignalsmithStretch<float> stretcher;
    stretcher.presetDefault(2, static_cast<float>(sampleRate));
    stretcher.setTransposeSemitones(static_cast<float>(semitoneShift));

    // Pre-prime the stretcher with seek() so the downbeat transient has zero latency offset
    const int seekLen = std::min(srcFrames, stretcher.inputLatency() + 512);
    if (seekLen > 0)
    {
        const float* seekPtrs[2] = { srcL, srcR };
        stretcher.seek(seekPtrs, seekLen, timeRatio);
    }

    constexpr int kChunkOut = 1024;
    juce::AudioBuffer<float> inChunk(2, kChunkOut * 4 + 64);
    juce::AudioBuffer<float> outChunk(2, kChunkOut);

    double readPos = 0.0;
    int written = 0;

    while (written < outFrames)
    {
        const int thisOut = std::min(kChunkOut, outFrames - written);
        const double nextRead = readPos + static_cast<double>(thisOut) * timeRatio;
        int thisIn = static_cast<int>(std::floor(nextRead)) - static_cast<int>(std::floor(readPos));
        thisIn = juce::jlimit(1, inChunk.getNumSamples(), thisIn);

        float* inL = inChunk.getWritePointer(0);
        float* inR = inChunk.getWritePointer(1);
        int baseIdx = static_cast<int>(std::floor(readPos));

        for (int i = 0; i < thisIn; ++i)
        {
            int idx = baseIdx + i;
            if (loopWrap)
            {
                idx = ((idx % srcFrames) + srcFrames) % srcFrames;
                inL[i] = srcL[idx];
                inR[i] = srcR[idx];
            }
            else if (idx >= 0 && idx < srcFrames)
            {
                inL[i] = srcL[idx];
                inR[i] = srcR[idx];
            }
            else
            {
                inL[i] = 0.0f;
                inR[i] = 0.0f;
            }
        }

        readPos = nextRead;

        const float* inPtrs[2] = { inL, inR };
        float* outPtrs[2] = { outChunk.getWritePointer(0), outChunk.getWritePointer(1) };
        stretcher.process(inPtrs, thisIn, outPtrs, thisOut);

        outBuffer.copyFrom(0, written, outChunk, 0, 0, thisOut);
        outBuffer.copyFrom(1, written, outChunk, 1, 0, thisOut);
        written += thisOut;
    }
}

juce::File BounceExporter::renderSlotToWav(const SlotVoice& slot,
                                           double targetBpm,
                                           int targetRootPitchClass,
                                           ScaleMode targetMode)
{
    auto asset = slot.getCurrentAssetUI();
    if (asset == nullptr)
        return {};

    const bool warp = slot.isWarpEnabled();
    double timeRatio = 1.0;
    if (warp && asset->sourceBpm > 20.0 && targetBpm > 20.0)
    {
        timeRatio = (targetBpm / asset->sourceBpm) * static_cast<double>(slot.getSpeedMultiplier());
        timeRatio = juce::jlimit(0.25, 4.0, timeRatio);
    }

    const int totalSemi = slot.getTotalSemitoneShift();
    const bool isLoop = (asset->metadata.sampleType == SampleType::Loop);

    juce::AudioBuffer<float> rendered;
    renderBufferThroughStretcher(asset->stereoBuffer,
                                 asset->assetSampleRate,
                                 timeRatio,
                                 totalSemi,
                                 isLoop,
                                 rendered);

    // Apply slot gain if non-zero
    float gainLinear = juce::Decibels::decibelsToGain(slot.getGainDb(), -60.0f);
    if (std::abs(gainLinear - 1.0f) > 0.005f)
        rendered.applyGain(gainLinear);

    auto baseName = juce::File(asset->metadata.filePath).getFileNameWithoutExtension();
    baseName = juce::File::createLegalFileName(baseName);

    juce::String keyTag = PitchUtils::pitchClassToString(targetRootPitchClass) +
                          (targetMode == ScaleMode::Minor ? "m" : "maj");
    juce::String bpmTag = juce::String(static_cast<int>(std::round(targetBpm))) + "bpm";
    juce::String shiftTag = (totalSemi >= 0 ? "+" : "") + juce::String(totalSemi) + "st";

    juce::String outName = baseName + "_" + bpmTag + "_" + keyTag + "_" + shiftTag + ".wav";
    juce::File outFile = getBounceDirectory().getChildFile(outName);

    if (writeBufferToWavFile(rendered, asset->assetSampleRate, outFile))
        return outFile;

    return {};
}

bool BounceExporter::renderSlotToFile(const SlotVoice& slot,
                                      double targetBpm,
                                      int targetRootPitchClass,
                                      ScaleMode targetMode,
                                      const juce::File& targetFile)
{
    auto asset = slot.getCurrentAssetUI();
    if (asset == nullptr)
        return false;

    juce::ignoreUnused(targetRootPitchClass, targetMode);

    const bool isLoop = (asset->metadata.sampleType == SampleType::Loop);
    double timeRatio = 1.0;
    if (isLoop && asset->sourceBpm > 20.0 && targetBpm > 20.0)
    {
        timeRatio = (targetBpm / asset->sourceBpm) * static_cast<double>(slot.getSpeedMultiplier());
        timeRatio = juce::jlimit(0.25, 4.0, timeRatio);
    }

    const int totalSemi = slot.getTotalSemitoneShift();

    juce::AudioBuffer<float> rendered;
    renderBufferThroughStretcher(asset->stereoBuffer,
                                 asset->assetSampleRate,
                                 timeRatio,
                                 totalSemi,
                                 isLoop,
                                 rendered);

    // Apply slot gain if non-zero
    float gainLinear = juce::Decibels::decibelsToGain(slot.getGainDb(), -60.0f);
    if (std::abs(gainLinear - 1.0f) > 0.005f)
        rendered.applyGain(gainLinear);

    return writeBufferToWavFile(rendered, asset->assetSampleRate, targetFile);
}

juce::File BounceExporter::renderSampleRecordToWav(const SampleRecord& record,
                                                   double targetBpm,
                                                   int semitoneShift,
                                                   int targetRootPitchClass,
                                                   ScaleMode targetMode)
{
    juce::File srcFile(record.filePath);
    if (!srcFile.existsAsFile())
        return {};

    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader(fm.createReaderFor(srcFile));
    if (reader == nullptr || reader->lengthInSamples <= 0 || reader->sampleRate <= 0.0)
        return {};

    const int numSamples = static_cast<int>(std::min<int64_t>(reader->lengthInSamples, static_cast<int64_t>(reader->sampleRate * 90.0)));
    juce::AudioBuffer<float> srcBuf(2, numSamples);
    reader->read(&srcBuf, 0, numSamples, 0, true, reader->numChannels > 1);
    if (reader->numChannels == 1)
        srcBuf.copyFrom(1, 0, srcBuf, 0, 0, numSamples);

    double timeRatio = 1.0;
    const bool isLoop = (record.sampleType == SampleType::Loop);
    if (isLoop && record.bpm.has_value() && *record.bpm > 20.0 && targetBpm > 20.0)
    {
        timeRatio = targetBpm / (*record.bpm);
        timeRatio = juce::jlimit(0.25, 4.0, timeRatio);
    }

    juce::AudioBuffer<float> rendered;
    renderBufferThroughStretcher(srcBuf,
                                 reader->sampleRate,
                                 timeRatio,
                                 semitoneShift,
                                 isLoop,
                                 rendered);

    auto baseName = srcFile.getFileNameWithoutExtension();
    baseName = juce::File::createLegalFileName(baseName);

    juce::String keyTag = PitchUtils::pitchClassToString(targetRootPitchClass) +
                          (targetMode == ScaleMode::Minor ? "m" : "maj");
    juce::String bpmTag = juce::String(static_cast<int>(std::round(targetBpm))) + "bpm";
    juce::String shiftTag = (semitoneShift >= 0 ? "+" : "") + juce::String(semitoneShift) + "st";

    juce::String outName = baseName + "_" + bpmTag + "_" + keyTag + "_" + shiftTag + ".wav";
    juce::File outFile = getBounceDirectory().getChildFile(outName);

    if (writeBufferToWavFile(rendered, reader->sampleRate, outFile))
        return outFile;

    return {};
}

juce::File BounceExporter::renderMasterStackToWav(const MixerEngine& mixer, int numBars)
{
    const double sampleRate = mixer.getEngineSampleRate();
    const double targetBpm = mixer.getMasterBpm();
    const double totalBeats = static_cast<double>(std::max(1, numBars) * 4);
    const double durationSec = (totalBeats * 60.0) / std::max(30.0, targetBpm);
    const int totalOutFrames = std::max(1, static_cast<int>(std::round(durationSec * sampleRate)));

    juce::AudioBuffer<float> masterBuffer(2, totalOutFrames);
    masterBuffer.clear();

    bool anySolo = false;
    for (int i = 0; i < MixerEngine::kNumSlots; ++i)
    {
        const auto& slot = mixer.getSlot(i);
        if (!slot.isEmpty() && slot.isSoloed())
        {
            anySolo = true;
            break;
        }
    }

    int activeRenderedCount = 0;

    for (int i = 0; i < MixerEngine::kNumSlots; ++i)
    {
        const auto& slot = mixer.getSlot(i);
        auto asset = slot.getCurrentAssetUI();
        if (asset == nullptr)
            continue;

        bool audible = !slot.isMuted() && (!anySolo || slot.isSoloed());
        if (!audible)
            continue;

        double timeRatio = 1.0;
        if (slot.isWarpEnabled() && asset->sourceBpm > 20.0 && targetBpm > 20.0)
        {
            timeRatio = (targetBpm / asset->sourceBpm) * static_cast<double>(slot.getSpeedMultiplier());
            timeRatio = juce::jlimit(0.25, 4.0, timeRatio);
        }

        const bool isLoop = (asset->metadata.sampleType == SampleType::Loop);
        juce::AudioBuffer<float> slotRendered;
        renderBufferThroughStretcher(asset->stereoBuffer,
                                     sampleRate,
                                     timeRatio,
                                     slot.getTotalSemitoneShift(),
                                     isLoop,
                                     slotRendered);

        const int slotFrames = slotRendered.getNumSamples();
        if (slotFrames <= 0)
            continue;

        const float linearGain = juce::Decibels::decibelsToGain(slot.getGainDb(), -60.0f);
        const float panVal = slot.getPan();
        const float angle = (panVal + 1.0f) * (juce::MathConstants<float>::pi * 0.25f);
        const float gL = linearGain * std::cos(angle) * 1.41421356f;
        const float gR = linearGain * std::sin(angle) * 1.41421356f;

        float* mL = masterBuffer.getWritePointer(0);
        float* mR = masterBuffer.getWritePointer(1);
        const float* sL = slotRendered.getReadPointer(0);
        const float* sR = slotRendered.getReadPointer(1);

        for (int f = 0; f < totalOutFrames; ++f)
        {
            if (isLoop)
            {
                int idx = f % slotFrames;
                mL[f] += sL[idx] * gL;
                mR[f] += sR[idx] * gR;
            }
            else if (f < slotFrames)
            {
                mL[f] += sL[f] * gL;
                mR[f] += sR[f] * gR;
            }
        }

        ++activeRenderedCount;
    }

    if (activeRenderedCount == 0)
        return {};

    // Apply master gain & soft limiter
    const float masterGain = juce::Decibels::decibelsToGain(mixer.getMasterGainDb(), -60.0f);
    for (int ch = 0; ch < 2; ++ch)
    {
        float* ptr = masterBuffer.getWritePointer(ch);
        for (int i = 0; i < totalOutFrames; ++i)
        {
            float v = ptr[i] * masterGain;
            if (std::abs(v) > 0.95f)
                v = std::tanh(v);
            ptr[i] = v;
        }
    }

    juce::String keyTag = PitchUtils::pitchClassToString(mixer.getTargetRootPitchClass()) +
                          (mixer.getTargetScaleMode() == ScaleMode::Minor ? "m" : "maj");
    juce::String bpmTag = juce::String(static_cast<int>(std::round(targetBpm))) + "bpm";
    juce::String outName = "CastingCouch_Stack_" + bpmTag + "_" + keyTag + ".wav";

    juce::File outFile = getBounceDirectory().getChildFile(outName);
    if (renderMasterStackToFile(mixer, numBars, outFile))
        return outFile;

    return {};
}

bool BounceExporter::renderMasterStackToFile(const MixerEngine& mixer,
                                             int numBars,
                                             const juce::File& targetFile)
{
    const double sampleRate = mixer.getEngineSampleRate();
    const double targetBpm = mixer.getMasterBpm();
    const double totalBeats = static_cast<double>(std::max(1, numBars) * 4);
    const double durationSec = (totalBeats * 60.0) / std::max(30.0, targetBpm);
    const int totalOutFrames = std::max(1, static_cast<int>(std::round(durationSec * sampleRate)));

    juce::AudioBuffer<float> masterBuffer(2, totalOutFrames);
    masterBuffer.clear();

    bool anySolo = false;
    for (int i = 0; i < MixerEngine::kNumSlots; ++i)
    {
        const auto& slot = mixer.getSlot(i);
        if (!slot.isEmpty() && slot.isSoloed())
        {
            anySolo = true;
            break;
        }
    }

    int activeRenderedCount = 0;

    for (int i = 0; i < MixerEngine::kNumSlots; ++i)
    {
        const auto& slot = mixer.getSlot(i);
        auto asset = slot.getCurrentAssetUI();
        if (asset == nullptr)
            continue;

        bool audible = !slot.isMuted() && (!anySolo || slot.isSoloed());
        if (!audible)
            continue;

        double timeRatio = 1.0;
        const bool isLoop = (asset->metadata.sampleType == SampleType::Loop);
        if (isLoop && asset->sourceBpm > 20.0 && targetBpm > 20.0)
        {
            timeRatio = (targetBpm / asset->sourceBpm) * static_cast<double>(slot.getSpeedMultiplier());
            timeRatio = juce::jlimit(0.25, 4.0, timeRatio);
        }

        juce::AudioBuffer<float> slotRendered;
        renderBufferThroughStretcher(asset->stereoBuffer,
                                     sampleRate,
                                     timeRatio,
                                     slot.getTotalSemitoneShift(),
                                     isLoop,
                                     slotRendered);

        const int slotFrames = slotRendered.getNumSamples();
        if (slotFrames <= 0)
            continue;

        const float linearGain = juce::Decibels::decibelsToGain(slot.getGainDb(), -60.0f);
        const float panVal = slot.getPan();
        const float angle = (panVal + 1.0f) * (juce::MathConstants<float>::pi * 0.25f);
        const float gL = linearGain * std::cos(angle) * 1.41421356f;
        const float gR = linearGain * std::sin(angle) * 1.41421356f;

        float* mL = masterBuffer.getWritePointer(0);
        float* mR = masterBuffer.getWritePointer(1);
        const float* sL = slotRendered.getReadPointer(0);
        const float* sR = slotRendered.getReadPointer(1);

        for (int f = 0; f < totalOutFrames; ++f)
        {
            if (isLoop)
            {
                int idx = f % slotFrames;
                mL[f] += sL[idx] * gL;
                mR[f] += sR[idx] * gR;
            }
            else if (f < slotFrames)
            {
                mL[f] += sL[f] * gL;
                mR[f] += sR[f] * gR;
            }
        }

        ++activeRenderedCount;
    }

    if (activeRenderedCount == 0)
        return false;

    // Apply master gain & soft limiter
    const float masterGain = juce::Decibels::decibelsToGain(mixer.getMasterGainDb(), -60.0f);
    for (int ch = 0; ch < 2; ++ch)
    {
        float* ptr = masterBuffer.getWritePointer(ch);
        for (int i = 0; i < totalOutFrames; ++i)
        {
            float v = ptr[i] * masterGain;
            if (std::abs(v) > 0.95f)
                v = std::tanh(v);
            ptr[i] = v;
        }
    }

    return writeBufferToWavFile(masterBuffer, sampleRate, targetFile);
}

} // namespace castingcouch
