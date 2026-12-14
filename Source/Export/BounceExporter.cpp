#include "BounceExporter.h"
#include <cmath>
#include <algorithm>
#include <numeric>
#include <vector>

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

namespace
{

// How one sample plays in the live engine (mirrors SlotVoice::renderNextBlock)
struct RenderPlan
{
    const LoadedAudioAsset* asset = nullptr;
    bool isLoop = false;
    bool beatLocked = false;
    double speedMult = 1.0;
    int semitones = 0;
    double inPerOut = 1.0;   // input frames consumed per output frame
    bool passThrough = false;
    RegionSpan region;       // the part of the sample played; reads are relative to its start
    float gainL = 1.0f;
    float gainR = 1.0f;
};

RenderPlan makePlan(const LoadedAudioAsset& asset,
                    bool warp,
                    double speedMult,
                    int semitones,
                    float gainDb,
                    float pan,
                    LoopRegion region,
                    double sampleRate,
                    double targetBpm)
{
    RenderPlan plan;
    plan.asset = &asset;
    plan.isLoop = (asset.metadata.sampleType == SampleType::Loop);
    plan.speedMult = speedMult;
    plan.semitones = semitones;
    plan.region = asset.getRegion(region);

    const double frames = static_cast<double>(asset.stereoBuffer.getNumSamples());
    plan.beatLocked = plan.isLoop && warp && targetBpm > 20.0 && plan.region.numBeats > 0.0;

    if (plan.beatLocked)
    {
        const double framesPerBeat = frames / asset.numBeats;
        plan.inPerOut = (targetBpm / 60.0) / sampleRate * speedMult * framesPerBeat;
    }
    else if (warp && asset.sourceBpm > 20.0 && targetBpm > 20.0)
    {
        plan.inPerOut = juce::jlimit(0.25, 4.0, (targetBpm / asset.sourceBpm) * speedMult);
    }

    plan.passThrough = !plan.beatLocked && semitones == 0 && std::abs(plan.inPerOut - 1.0) < 0.001;

    const float linearGain = juce::Decibels::decibelsToGain(gainDb, -60.0f);
    const float angle = (pan + 1.0f) * (juce::MathConstants<float>::pi * 0.25f);
    plan.gainL = linearGain * std::cos(angle) * 1.41421356f;
    plan.gainR = linearGain * std::sin(angle) * 1.41421356f;
    return plan;
}

// withRegion false renders the whole sample whatever part the slot plays (drag-out hands over the whole sample)
RenderPlan makePlanForSlot(const SlotVoice& slot, const LoadedAudioAsset& asset, double sampleRate, double targetBpm,
                           bool withPan, bool withRegion)
{
    return makePlan(asset,
                    slot.isWarpEnabled(),
                    static_cast<double>(slot.getSpeedMultiplier()),
                    slot.getTotalSemitoneShift(),
                    slot.getGainDb(),
                    withPan ? slot.getPan() : 0.0f,
                    withRegion ? slot.getLoopRegion() : LoopRegion::Whole,
                    sampleRate,
                    targetBpm);
}

// Renders a sample into `out` as the live engine plays it with the transport already running:
// loops read continuously from the master beat grid (wrapping), one-shots start on frame 0.
void renderPlanInto(const RenderPlan& plan, double sampleRate, juce::AudioBuffer<float>& out)
{
    const auto& src = plan.asset->stereoBuffer;
    const int srcStart = plan.region.startFrame;
    const int srcFrames = plan.region.numFrames;
    const int outFrames = out.getNumSamples();
    if (srcFrames <= 0 || outFrames <= 0)
        return;

    const float* srcL = src.getReadPointer(0);
    const float* srcR = src.getNumChannels() > 1 ? src.getReadPointer(1) : srcL;

    auto readSample = [&](int64_t idx, float& l, float& r)
    {
        if (plan.isLoop)
        {
            idx %= srcFrames;
            if (idx < 0)
                idx += srcFrames;
        }
        else if (idx < 0 || idx >= srcFrames)
        {
            l = r = 0.0f;
            return;
        }
        l = srcL[srcStart + idx];
        r = srcR[srcStart + idx];
    };

    float* mL = out.getWritePointer(0);
    float* mR = out.getWritePointer(1);

    if (plan.passThrough)
    {
        for (int f = 0; f < outFrames; ++f)
        {
            float l, r;
            readSample(f, l, r);
            mL[f] += l * plan.gainL;
            mR[f] += r * plan.gainR;
        }
        return;
    }

    signalsmith::stretch::SignalsmithStretch<float> stretcher;
    stretcher.presetDefault(2, static_cast<float>(sampleRate));
    stretcher.setTransposeSemitones(static_cast<float>(plan.semitones));

    // Feed input ahead by the stretcher's latency so what comes out lands on the grid
    const double latencyIn = static_cast<double>(stretcher.inputLatency()) +
                             static_cast<double>(stretcher.outputLatency()) * plan.inPerOut;

    // Start before frame 0 so the stretcher is already in steady state when the render begins
    const int64_t preRoll = 2 * static_cast<int64_t>(stretcher.blockSamples()) + stretcher.outputLatency();

    constexpr int kChunk = 1024;
    const int maxIn = static_cast<int>(std::ceil(kChunk * plan.inPerOut)) + 2;
    juce::AudioBuffer<float> inChunk(2, maxIn);
    juce::AudioBuffer<float> outChunk(2, kChunk);

    for (int64_t f = -preRoll; f < outFrames;)
    {
        const int n = static_cast<int>(std::min<int64_t>(kChunk, outFrames - f));

        // Positions from the absolute frame index, so the read position never drifts
        const double startPos = static_cast<double>(f) * plan.inPerOut + latencyIn;
        const double endPos = static_cast<double>(f + n) * plan.inPerOut + latencyIn;
        const int64_t startIdx = static_cast<int64_t>(std::floor(startPos));
        const int numIn = juce::jlimit(1, maxIn, static_cast<int>(static_cast<int64_t>(std::floor(endPos)) - startIdx));

        float* inL = inChunk.getWritePointer(0);
        float* inR = inChunk.getWritePointer(1);
        for (int i = 0; i < numIn; ++i)
            readSample(startIdx + i, inL[i], inR[i]);

        const float* inPtrs[2] = { inL, inR };
        float* outPtrs[2] = { outChunk.getWritePointer(0), outChunk.getWritePointer(1) };
        stretcher.process(inPtrs, numIn, outPtrs, n);

        for (int i = 0; i < n; ++i)
        {
            const int64_t dst = f + i;
            if (dst < 0)
                continue;
            mL[dst] += outPtrs[0][i] * plan.gainL;
            mR[dst] += outPtrs[1][i] * plan.gainR;
        }

        f += n;
    }
}

// One pass of a sample at the target tempo: exactly one loop cycle (so it loops seamlessly),
// or the whole one-shot.
int naturalLengthFrames(const RenderPlan& plan, double sampleRate, double targetBpm)
{
    if (plan.beatLocked)
    {
        const double masterBeats = plan.region.numBeats / plan.speedMult;
        return std::max(1, static_cast<int>(std::round(masterBeats * 60.0 / targetBpm * sampleRate)));
    }
    return std::max(1, static_cast<int>(std::round(plan.region.numFrames / plan.inPerOut)));
}

bool renderPlanToFile(const RenderPlan& plan, double sampleRate, double targetBpm, const juce::File& targetFile)
{
    juce::AudioBuffer<float> buffer(2, naturalLengthFrames(plan, sampleRate, targetBpm));
    buffer.clear();
    renderPlanInto(plan, sampleRate, buffer);
    return BounceExporter::writeBufferToWavFile(buffer, sampleRate, targetFile);
}

// Length of a loop in master beats, if it is a whole number of beats
int loopLengthInMasterBeats(const RenderPlan& plan)
{
    if (!plan.beatLocked)
        return 0;

    const double beats = plan.region.numBeats / plan.speedMult;
    const double rounded = std::round(beats);
    if (rounded < 1.0 || std::abs(beats - rounded) > 0.01)
        return 0;
    return static_cast<int>(rounded);
}

// Picks an export length that every beat-locked loop divides evenly (so the file loops seamlessly),
// at least 4 bars, and long enough for any one-shot to finish.
int computeAutoExportBeats(const std::vector<RenderPlan>& plans, double sampleRate, double targetBpm)
{
    constexpr int kMinBeats = 16;       // 4 bars
    constexpr int kMaxCycleBeats = 256; // 64 bars

    int cycle = 4; // whole bars
    int longestLoop = 0;
    bool cycleOverflow = false;
    double longestOneShotBeats = 0.0;

    for (const auto& plan : plans)
    {
        if (const int len = loopLengthInMasterBeats(plan); len > 0)
        {
            longestLoop = std::max(longestLoop, len);
            const int next = std::lcm(cycle, len);
            if (next > kMaxCycleBeats)
                cycleOverflow = true;
            else
                cycle = next;
        }
        else if (!plan.isLoop)
        {
            const double outFrames = plan.region.numFrames / plan.inPerOut;
            longestOneShotBeats = std::max(longestOneShotBeats, outFrames / sampleRate * targetBpm / 60.0);
        }
    }

    if (cycleOverflow)
        cycle = ((longestLoop + 3) / 4) * 4;

    const double needed = std::max(static_cast<double>(kMinBeats), longestOneShotBeats);
    const int repeats = std::max(1, static_cast<int>(std::ceil(needed / cycle - 1.0e-6)));
    return cycle * repeats;
}

juce::String renderedFileName(const juce::String& sourcePath,
                              double targetBpm,
                              int targetRootPitchClass,
                              ScaleMode targetMode,
                              int semitones,
                              double speedMult)
{
    auto baseName = juce::File::createLegalFileName(juce::File(sourcePath).getFileNameWithoutExtension());

    juce::String keyTag = targetRootPitchClass >= 0
        ? PitchUtils::pitchClassToString(targetRootPitchClass) + (targetMode == ScaleMode::Minor ? "m" : "maj")
        : juce::String("anykey");
    juce::String bpmTag = juce::String(static_cast<int>(std::round(targetBpm))) + "bpm";
    juce::String shiftTag = (semitones >= 0 ? "+" : "") + juce::String(semitones) + "st";

    juce::String name = baseName + "_" + bpmTag + "_" + keyTag + "_" + shiftTag;
    if (std::abs(speedMult - 1.0) > 0.001)
        name << "_x" << juce::String(speedMult, 2).trimCharactersAtEnd("0").trimCharactersAtEnd(".");
    return name + ".wav";
}

} // namespace

juce::File BounceExporter::renderSlotToWav(const SlotVoice& slot, const MixerEngine& mixer)
{
    auto asset = slot.getCurrentAssetUI();
    if (asset == nullptr)
        return {};

    const double targetBpm = mixer.getMasterBpm();
    const double sampleRate = mixer.getEngineSampleRate();

    auto outFile = getBounceDirectory().getChildFile(
        renderedFileName(asset->metadata.filePath, targetBpm,
                         mixer.getTargetRootPitchClass(), mixer.getTargetScaleMode(),
                         slot.getTotalSemitoneShift(), slot.getSpeedMultiplier()));

    const auto plan = makePlanForSlot(slot, *asset, sampleRate, targetBpm, false, false);
    return renderPlanToFile(plan, sampleRate, targetBpm, outFile) ? outFile : juce::File();
}

bool BounceExporter::renderSlotToFile(const SlotVoice& slot,
                                      const MixerEngine& mixer,
                                      const juce::File& targetFile)
{
    auto asset = slot.getCurrentAssetUI();
    if (asset == nullptr)
        return false;

    const double targetBpm = mixer.getMasterBpm();
    const double sampleRate = mixer.getEngineSampleRate();
    const auto plan = makePlanForSlot(slot, *asset, sampleRate, targetBpm, false, true);
    return renderPlanToFile(plan, sampleRate, targetBpm, targetFile);
}

juce::File BounceExporter::renderSampleRecordToWav(MixerEngine& mixer, const SampleRecord& record)
{
    // Decoded exactly as loading it into a slot would, so it renders as it previews
    auto asset = mixer.decodeAndResampleAsset(record);
    if (asset == nullptr)
        return {};

    const double targetBpm = mixer.getMasterBpm();
    const double sampleRate = mixer.getEngineSampleRate();
    const int semitones = mixer.computeAutoShiftForRecord(record);
    const bool warp = (record.sampleType == SampleType::Loop) && record.bpm.has_value();

    auto outFile = getBounceDirectory().getChildFile(
        renderedFileName(record.filePath, targetBpm,
                         mixer.getTargetRootPitchClass(), mixer.getTargetScaleMode(),
                         semitones, 1.0));

    const auto plan = makePlan(*asset, warp, 1.0, semitones, 0.0f, 0.0f, LoopRegion::Whole, sampleRate, targetBpm);
    return renderPlanToFile(plan, sampleRate, targetBpm, outFile) ? outFile : juce::File();
}

juce::File BounceExporter::renderMasterStackToWav(const MixerEngine& mixer, int numBars)
{
    const double targetBpm = mixer.getMasterBpm();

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
    const double targetBpm = std::max(30.0, mixer.getMasterBpm());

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

    // Keep the assets alive for the whole render
    std::vector<std::shared_ptr<LoadedAudioAsset>> assets;
    std::vector<RenderPlan> plans;

    for (int i = 0; i < MixerEngine::kNumSlots; ++i)
    {
        const auto& slot = mixer.getSlot(i);
        auto asset = slot.getCurrentAssetUI();
        if (asset == nullptr || asset->stereoBuffer.getNumSamples() <= 0)
            continue;

        const bool audible = !slot.isMuted() && (!anySolo || slot.isSoloed());
        if (!audible)
            continue;

        plans.push_back(makePlanForSlot(slot, *asset, sampleRate, targetBpm, true, true));
        assets.push_back(std::move(asset));
    }

    if (plans.empty())
        return false;

    const int totalBeats = numBars > 0 ? numBars * 4
                                       : computeAutoExportBeats(plans, sampleRate, targetBpm);
    const double durationSec = (static_cast<double>(totalBeats) * 60.0) / targetBpm;
    const int totalOutFrames = std::max(1, static_cast<int>(std::round(durationSec * sampleRate)));

    juce::AudioBuffer<float> masterBuffer(2, totalOutFrames);
    masterBuffer.clear();

    for (const auto& plan : plans)
        renderPlanInto(plan, sampleRate, masterBuffer);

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
