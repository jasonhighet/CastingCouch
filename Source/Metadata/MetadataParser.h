#pragma once

#include "SampleMetadata.h"

namespace castingcouch
{

class MetadataParser
{
public:
    MetadataParser();
    ~MetadataParser() = default;

    // Checks if a file is a supported audio extension (.wav, .aif, .aiff, .flac, .mp3, .ogg)
    // and NOT a companion file (.asd, .pk, .xmp, .txt, .pdf, .fst, .fxb)
    static bool isSupportedAudioFile(const juce::File& file);

    // Checks if a file is an unhydrated OneDrive / cloud-only placeholder on Windows.
    // Never opens the file handle, preventing unintended OneDrive downloads.
    static bool isCloudOnlyFile(const juce::File& file);

    // Full ingestion pipeline for a discovered audio file
    bool parseFile(const juce::File& file,
                   const juce::File& libraryRoot,
                   SampleRecord& outRecord);

    // Exposes individual stages for unit testing & verification
    static bool parseRegexFromNameAndFolder(const juce::String& fileNameWithoutExt,
                                            const juce::String& parentFolderName,
                                            std::optional<double>& outBpm,
                                            std::optional<int>& outRootPitchClass,
                                            ScaleMode& outMode);

    static bool parseKeyFromFolder(const juce::String& folderName,
                                   std::optional<int>& outRoot,
                                   ScaleMode& outMode);

    static bool parseAbletonAsdFile(const juce::File& asdFile,
                                    std::optional<double>& outBpm);

    static bool parseWavChunks(const juce::File& wavFile,
                               int& outSampleRate,
                               int& outChannels,
                               int64_t& outTotalFrames,
                               std::optional<double>& outAcidBpm,
                               std::optional<int>& outRootPitchClass);

    static std::optional<double> inferBpmFromDuration(double durationSec);

    static SampleType classifySampleType(const juce::String& fileName,
                                         const juce::String& folderPath,
                                         double durationSec,
                                         bool hasExplicitBpm);

private:
    juce::AudioFormatManager formatManager;
};

} // namespace castingcouch
