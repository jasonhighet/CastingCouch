#include "MetadataParser.h"
#include <regex>
#include <cmath>
#include <cstring>

#if JUCE_WINDOWS
 #include <windows.h>
#endif

namespace castingcouch
{

MetadataParser::MetadataParser()
{
    formatManager.registerBasicFormats();
}

bool MetadataParser::isSupportedAudioFile(const juce::File& file)
{
    auto ext = file.getFileExtension().toLowerCase();
    if (ext == ".asd" || ext == ".pk" || ext == ".xmp" || ext == ".txt" ||
        ext == ".pdf" || ext == ".fst" || ext == ".fxb" || ext == ".ps1" || ext == ".db")
    {
        return false;
    }

    return (ext == ".wav" || ext == ".aif" || ext == ".aiff" ||
            ext == ".flac" || ext == ".mp3" || ext == ".ogg");
}

bool MetadataParser::isCloudOnlyFile(const juce::File& file)
{
#if JUCE_WINDOWS
    DWORD attrs = GetFileAttributesW(file.getFullPathName().toWideCharPointer());
    if (attrs == INVALID_FILE_ATTRIBUTES)
        return true;

    // Windows Cloud Files API / OneDrive Files On-Demand attributes:
    // FILE_ATTRIBUTE_OFFLINE               = 0x00001000
    // FILE_ATTRIBUTE_RECALL_ON_OPEN        = 0x00040000
    // FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS = 0x00400000
    constexpr DWORD kCloudDehydratedMask = 0x00001000 | 0x00040000 | 0x00400000;
    if ((attrs & kCloudDehydratedMask) != 0)
        return true;
#else
    juce::ignoreUnused(file);
#endif
    return false;
}

static void extractTokensFromString(const std::string& text,
                                    std::optional<double>& ioBpm,
                                    std::optional<int>& ioRoot,
                                    ScaleMode& ioMode)
{
    // 1. BPM Extraction (PRD Section 3.3A.1)
    // Pattern: (?i)(?:^|[_ -]|BPM)(\d{2,3})(?:[_ -]|bpm|\.wav|\.aif|$)
    if (!ioBpm.has_value())
    {
        static const std::regex bpmExplicitRegex(
            R"((?:^|[_ \-\(\[]|bpm\s*)(\d{2,3})\s*bpm(?:[_ \-\)\]\.]|$))",
            std::regex_constants::icase | std::regex_constants::optimize);

        static const std::regex bpmTokenRegex(
            R"((?:^|[_ \-]|BPM)(\d{2,3})(?:[_ \-]|bpm|\.wav|\.aif|$))",
            std::regex_constants::icase | std::regex_constants::optimize);

        std::smatch match;
        if (std::regex_search(text, match, bpmExplicitRegex))
        {
            int val = std::stoi(match[1].str());
            if (val >= 55 && val <= 220)
                ioBpm = static_cast<double>(val);
        }

        if (!ioBpm.has_value())
        {
            auto begin = std::sregex_iterator(text.begin(), text.end(), bpmTokenRegex);
            auto end = std::sregex_iterator();
            for (auto it = begin; it != end; ++it)
            {
                int val = std::stoi((*it)[1].str());
                // Filter out common 2-digit track index numbers like 01, 02 unless >= 60 BPM
                std::string rawStr = (*it)[1].str();
                if (rawStr.size() >= 2 && rawStr[0] == '0')
                    continue;
                if (val >= 65 && val <= 205)
                {
                    ioBpm = static_cast<double>(val);
                    break;
                }
            }
        }
    }

    // 2. Key & Scale Mode Extraction (PRD Section 3.3A.2)
    // Pattern: (?i)(?:^|[_ -])([A-G][#b]?)(maj|min|m)(?:[0-9]|add|sus|dim|aug|[_ -]|\.wav|\.aif|$)
    if (!ioRoot.has_value() || ioMode == ScaleMode::Unknown)
    {
        static const std::regex keyModeRegex(
            R"((?:^|[_ \-\(\[/])([A-G][#b]?)\s*(major|maj|minor|min|m)(?:[0-9]|add|sus|dim|aug|[_ \-\)\]\./]|\.wav|\.aif|$))",
            std::regex_constants::icase | std::regex_constants::optimize);

        std::smatch match;
        if (std::regex_search(text, match, keyModeRegex))
        {
            int pc = PitchUtils::parseNoteName(juce::String(match[1].str()));
            if (pc >= 0)
            {
                ioRoot = pc;
                auto modeStr = juce::String(match[2].str()).toLowerCase();
                if (modeStr.startsWith("maj"))
                    ioMode = ScaleMode::Major;
                else
                    ioMode = ScaleMode::Minor;
            }
        }
    }

    // 3. Multi-Sample / Root-Only Extraction (PRD Section 3.3A.3)
    // Pattern: (?i)(?:^|[_ -])([A-G][#b]?)(?:chord/octave)?(?:[_ -]|\.wav|\.aif|$)
    if (!ioRoot.has_value())
    {
        static const std::regex rootOnlyRegex(
            R"((?:^|[_ \-\(\[/])([A-G][#b]?)(?:(?:[0-9]{1,2})?(?:sus[24]?|dim7?|aug|add[0-9]+)|[0-9]{1,2})?(?:[_ \-\)\]\./]|\.wav|\.aif|$))",
            std::regex_constants::icase | std::regex_constants::optimize);

        auto begin = std::sregex_iterator(text.begin(), text.end(), rootOnlyRegex);
        auto end = std::sregex_iterator();
        for (auto it = begin; it != end; ++it)
        {
            std::string noteToken = (*it)[1].str();
            std::string fullMatch = (*it)[0].str();
            // Avoid matching plain single letter "A" as an English indefinite article (e.g. "a great sound")
            // BUT accept 'A' when:
            // 1. It has an underscore, octave/chord digit, or chord quality (e.g. "120_A", "A4", "A9", "Asus4")
            // 2. It is in parentheses/brackets (e.g. "(A)" or "[A]")
            // 3. It is preceded by a number / BPM (e.g. "12 120 A" or "03 A 114")
            // 4. It is followed by a number / BPM (e.g. "03 A 114" or "A 114")
            // 5. It is at the end of the text/stem (e.g. "12 120 A" or "Bass A.wav")
            if (noteToken == "A" || noteToken == "a")
            {
                auto lowerFull = juce::String(fullMatch).toLowerCase();
                bool hasUnderscoreOrOctave = (fullMatch.find('_') != std::string::npos) ||
                                             (fullMatch.find_first_of("0123456789") != std::string::npos) ||
                                             lowerFull.contains("sus") || lowerFull.contains("dim") ||
                                             lowerFull.contains("aug") || lowerFull.contains("add");
                bool isBracketed = false;
                bool precededByNumber = false;
                bool followedByNumber = false;
                bool isAtEnd = false;

                size_t pos = it->position(1);
                size_t endPos = pos + noteToken.size();

                if (pos > 0 && (text[pos - 1] == '(' || text[pos - 1] == '['))
                {
                    if (endPos < text.size() && (text[endPos] == ')' || text[endPos] == ']'))
                        isBracketed = true;
                }

                if (pos > 0)
                {
                    size_t prevNonSpace = text.find_last_not_of(" \t_-(/[", pos - 1);
                    if (prevNonSpace != std::string::npos && std::isdigit(static_cast<unsigned char>(text[prevNonSpace])))
                        precededByNumber = true;
                }

                if (endPos < text.size())
                {
                    size_t nextNonSpace = text.find_first_not_of(" \t_-)/]", endPos);
                    if (nextNonSpace != std::string::npos)
                    {
                        if (std::isdigit(static_cast<unsigned char>(text[nextNonSpace])))
                        {
                            followedByNumber = true;
                        }
                        else
                        {
                            std::string rest = text.substr(nextNonSpace);
                            std::string lowerRest = juce::String(rest).toLowerCase().toStdString();
                            if (lowerRest.rfind("bpm", 0) == 0 ||
                                lowerRest.rfind(".wav", 0) == 0 ||
                                lowerRest.rfind(".aif", 0) == 0 ||
                                lowerRest.rfind(".mp3", 0) == 0 ||
                                lowerRest.rfind(".flac", 0) == 0)
                            {
                                isAtEnd = true;
                            }
                        }
                    }
                    else
                    {
                        isAtEnd = true;
                    }
                }
                else
                {
                    isAtEnd = true;
                }

                // If at end, require that it was preceded by a number, delimiter, or start of string
                if (isAtEnd)
                {
                    size_t prevNonSpace = (pos > 0) ? text.find_last_not_of(" \t_-(", pos - 1) : std::string::npos;
                    if (prevNonSpace != std::string::npos && !precededByNumber && (pos > 0 && text[pos - 1] != '_' && text[pos - 1] != '-' && text[pos - 1] != '(' && text[pos - 1] != '[' && text[pos - 1] != '/'))
                    {
                        isAtEnd = false;
                    }
                }

                if (!hasUnderscoreOrOctave && !isBracketed && !precededByNumber && !followedByNumber && !isAtEnd)
                    continue;
            }

            int pc = PitchUtils::parseNoteName(juce::String(noteToken));
            if (pc >= 0)
            {
                ioRoot = pc;
                // Bare note without 'm'/'min' leaves ioMode as ScaleMode::Unknown (unflagged root)
                break;
            }
        }
    }
}

bool MetadataParser::parseRegexFromNameAndFolder(const juce::String& fileName,
                                                 const juce::String& parentFolderName,
                                                 std::optional<double>& outBpm,
                                                 std::optional<int>& outRootPitchClass,
                                                 ScaleMode& outMode)
{
    outBpm.reset();
    outRootPitchClass.reset();
    outMode = ScaleMode::Unknown;

    auto cleanFile = fileName.trim().toStdString();
    extractTokensFromString(cleanFile, outBpm, outRootPitchClass, outMode);

    // 4. Parent Directory Context Fallback (PRD Section 3.3A.4)
    if (!outBpm.has_value() || !outRootPitchClass.has_value())
    {
        auto cleanFolder = parentFolderName.trim().toStdString();
        extractTokensFromString(cleanFolder, outBpm, outRootPitchClass, outMode);
    }

    return outBpm.has_value() || outRootPitchClass.has_value();
}

bool MetadataParser::parseKeyFromFolder(const juce::String& folderName,
                                        std::optional<int>& outRoot,
                                        ScaleMode& outMode)
{
    outRoot.reset();
    outMode = ScaleMode::Unknown;

    auto s = folderName.trim().toStdString();
    if (s.empty())
        return false;

    // 1. Exact note/mode folder name (e.g. "A", "C#", "F#m", "Dmin", "Bbmaj")
    static const std::regex exactRegex(R"(^([A-G][#b]?)(m|min|maj|major)?$)",
                                       std::regex_constants::icase | std::regex_constants::optimize);
    std::smatch m;
    if (std::regex_match(s, m, exactRegex))
    {
        int pc = PitchUtils::parseNoteName(juce::String(m[1].str()));
        if (pc >= 0)
        {
            outRoot = pc;
            if (m[2].matched)
            {
                auto modeStr = juce::String(m[2].str()).toLowerCase();
                outMode = modeStr.startsWith("maj") ? ScaleMode::Major : ScaleMode::Minor;
            }
            return true;
        }
    }

    // 2. Explicit key prefix (e.g. "Kit_02_(Key_C#)", "Key: A minor", "Key - F#")
    static const std::regex prefixRegex(
        R"((?:^|[_ \-\(\[/])(?:key|scale)\s*[:\-_ ]?\s*([A-G][#b]?)\s*(major|maj|minor|min|m)?(?:[_ \-\)\]\./]|\b|$))",
        std::regex_constants::icase | std::regex_constants::optimize);
    if (std::regex_search(s, m, prefixRegex))
    {
        int pc = PitchUtils::parseNoteName(juce::String(m[1].str()));
        if (pc >= 0)
        {
            outRoot = pc;
            if (m[2].matched)
            {
                auto modeStr = juce::String(m[2].str()).toLowerCase();
                outMode = modeStr.startsWith("maj") ? ScaleMode::Major : ScaleMode::Minor;
            }
            return true;
        }
    }

    // 3. Key + scale mode inside folder (e.g. "124 BPM D minor", "Kit 01 F#m")
    static const std::regex modeRegex(
        R"((?:^|[_ \-\(\[/])([A-G][#b]?)\s*(major|maj|minor|min|m)(?:[_ \-\)\]\./]|\b|$))",
        std::regex_constants::icase | std::regex_constants::optimize);
    if (std::regex_search(s, m, modeRegex))
    {
        int pc = PitchUtils::parseNoteName(juce::String(m[1].str()));
        if (pc >= 0)
        {
            outRoot = pc;
            auto modeStr = juce::String(m[2].str()).toLowerCase();
            outMode = modeStr.startsWith("maj") ? ScaleMode::Major : ScaleMode::Minor;
            return true;
        }
    }

    // 4. Note/Key in parentheses or brackets (e.g. "Rhythm(A)", "Kit_03_(A)", "[F#m]")
    static const std::regex bracketRegex(
        R"([(\[]\s*([A-G][#b]?)\s*(major|maj|minor|min|m)?\s*[)\]])",
        std::regex_constants::icase | std::regex_constants::optimize);
    if (std::regex_search(s, m, bracketRegex))
    {
        int pc = PitchUtils::parseNoteName(juce::String(m[1].str()));
        if (pc >= 0)
        {
            outRoot = pc;
            if (m[2].matched)
            {
                auto modeStr = juce::String(m[2].str()).toLowerCase();
                outMode = modeStr.startsWith("maj") ? ScaleMode::Major : ScaleMode::Minor;
            }
            return true;
        }
    }

    // 5. Note/Key bounded by number or delimiter before and/or after, or at end (e.g. "03 A 114", "14 A 105", "12 120 A", "Kit 01 128 D")
    std::optional<double> dummyBpm;
    extractTokensFromString(s, dummyBpm, outRoot, outMode);
    if (outRoot.has_value())
        return true;

    return false;
}

bool MetadataParser::parseAbletonAsdFile(const juce::File& asdFile,
                                         std::optional<double>& outBpm)
{
    if (!asdFile.existsAsFile() || isCloudOnlyFile(asdFile))
        return false;

    juce::MemoryBlock mb;
    if (!asdFile.loadFileAsData(mb) || mb.getSize() < 256)
        return false;

    const auto* bytes = static_cast<const uint8_t*>(mb.getData());
    const size_t size = mb.getSize();

    // Strategy 1: Locate SampleData Granularity signature and the first SampleOverViewLevel marker after it.
    // Verified against Ableton Live 10/11/12 .asd binary format:
    // Right before "\x00\x13SampleOverViewLevel" is BeatTrackState containing the 7-element Bpms float32 array
    // and InitialBPM float32.
    static const uint8_t kGranularitySig[12] = {
        0x00, 0x00, 0xf0, 0x41, // 30.0f
        0x00, 0x00, 0x82, 0x42, // 65.0f
        0x00, 0x00, 0xc8, 0x41  // 25.0f
    };
    static const char kOverviewSig[] = "\x00\x13SampleOverViewLevel";
    constexpr size_t kOverviewSigLen = 21;

    size_t granPos = 0;
    bool foundGran = false;
    for (size_t i = 0; i + sizeof(kGranularitySig) < size; ++i)
    {
        if (std::memcmp(bytes + i, kGranularitySig, sizeof(kGranularitySig)) == 0)
        {
            granPos = i;
            foundGran = true;
            break;
        }
    }

    if (foundGran)
    {
        for (size_t i = granPos + 28; i + kOverviewSigLen <= size; ++i)
        {
            if (std::memcmp(bytes + i, kOverviewSig, kOverviewSigLen) == 0)
            {
                // Check BeatTrackState 7-element BPM float32 array at (i - 128 .. i - 100)
                // Look for uint32 count == 7 followed by 7 valid identical/similar float32 BPMs
                size_t searchStart = (i > 220) ? (i - 220) : granPos;
                for (size_t k = searchStart; k + 32 <= i; ++k)
                {
                    uint32_t arrLen = 0;
                    std::memcpy(&arrLen, bytes + k, sizeof(uint32_t));
                    if (arrLen >= 4 && arrLen <= 16 && k + 4 + arrLen * 4 <= i)
                    {
                        float firstBpm = 0.0f;
                        std::memcpy(&firstBpm, bytes + k + 4, sizeof(float));
                        if (std::isfinite(firstBpm) && firstBpm >= 45.0f && firstBpm <= 240.0f)
                        {
                            bool allConsistent = true;
                            for (uint32_t m = 1; m < arrLen; ++m)
                            {
                                float b = 0.0f;
                                std::memcpy(&b, bytes + k + 4 + m * 4, sizeof(float));
                                if (!std::isfinite(b) || std::abs(b - firstBpm) > 5.0f)
                                {
                                    allConsistent = false;
                                    break;
                                }
                            }
                            if (allConsistent)
                            {
                                outBpm = std::round(static_cast<double>(firstBpm) * 100.0) / 100.0;
                                return true;
                            }
                        }
                    }
                }
                break;
            }
        }
    }

    // Strategy 2: Legacy Ableton Live .asd WarpMarker pair scan
    static const char kWarpMarker[] = "WarpMarker";
    for (size_t i = 0; i + 48 < size; ++i)
    {
        if (std::memcmp(bytes + i, kWarpMarker, 10) == 0)
        {
            double s1 = 0.0, b1 = 0.0, s2 = 0.0, b2 = 0.0;
            std::memcpy(&s1, bytes + i + 14, 8);
            std::memcpy(&b1, bytes + i + 22, 8);
            std::memcpy(&s2, bytes + i + 30, 8);
            std::memcpy(&b2, bytes + i + 38, 8);
            if (std::isfinite(s1) && std::isfinite(s2) && std::isfinite(b1) && std::isfinite(b2) &&
                (s2 - s1) > 0.01 && (b2 - b1) > 0.01)
            {
                double bpm = ((b2 - b1) * 60.0) / (s2 - s1);
                if (bpm >= 45.0 && bpm <= 240.0)
                {
                    outBpm = std::round(bpm * 100.0) / 100.0;
                    return true;
                }
            }
        }
    }

    return false;
}

bool MetadataParser::parseWavChunks(const juce::File& wavFile,
                                    int& outSampleRate,
                                    int& outChannels,
                                    int64_t& outTotalFrames,
                                    std::optional<double>& outAcidBpm,
                                    std::optional<int>& outRootPitchClass)
{
    juce::FileInputStream stream(wavFile);
    if (!stream.openedOk())
        return false;

    char riffHeader[12] = {};
    if (stream.read(riffHeader, 12) != 12)
        return false;

    if (std::memcmp(riffHeader, "RIFF", 4) != 0 || std::memcmp(riffHeader + 8, "WAVE", 4) != 0)
        return false;

    bool foundFmt = false;
    bool foundData = false;
    int blockAlign = 0;
    int bitsPerSample = 16;

    while (!stream.isExhausted())
    {
        char chunkId[4] = {};
        uint32_t chunkSize = 0;
        if (stream.read(chunkId, 4) != 4)
            break;
        if (stream.read(&chunkSize, 4) != 4)
            break;

        int64_t chunkStartPos = stream.getPosition();
        int64_t nextChunkPos = chunkStartPos + static_cast<int64_t>(chunkSize) + (chunkSize & 1);
        if (chunkSize == 0 || nextChunkPos <= chunkStartPos || nextChunkPos > stream.getTotalLength() + 16)
            break;

        if (std::memcmp(chunkId, "fmt ", 4) == 0 && chunkSize >= 16)
        {
            uint16_t audioFormat = 0;
            uint16_t numChannels = 0;
            uint32_t sampleRate = 0;
            uint32_t byteRate = 0;
            uint16_t align = 0;
            uint16_t bps = 0;

            stream.read(&audioFormat, 2);
            stream.read(&numChannels, 2);
            stream.read(&sampleRate, 4);
            stream.read(&byteRate, 4);
            stream.read(&align, 2);
            stream.read(&bps, 2);

            if (sampleRate > 0 && numChannels > 0)
            {
                outSampleRate = static_cast<int>(sampleRate);
                outChannels = static_cast<int>(numChannels);
                blockAlign = static_cast<int>(align);
                bitsPerSample = static_cast<int>(bps);
                foundFmt = true;
            }
        }
        else if (std::memcmp(chunkId, "data", 4) == 0)
        {
            if (foundFmt && blockAlign > 0)
            {
                outTotalFrames = static_cast<int64_t>(chunkSize) / blockAlign;
                foundData = true;
            }
            else if (foundFmt && bitsPerSample > 0 && outChannels > 0)
            {
                int bytesPerFrame = (bitsPerSample / 8) * outChannels;
                if (bytesPerFrame > 0)
                {
                    outTotalFrames = static_cast<int64_t>(chunkSize) / bytesPerFrame;
                    foundData = true;
                }
            }
        }
        else if (std::memcmp(chunkId, "acid", 4) == 0 && chunkSize >= 24)
        {
            // ACIDizer chunk layout:
            // uint32 typeFlags (0..4)
            // uint16 rootNote  (4..6) -> MIDI note (e.g. 60 = C)
            // uint16 unknown1  (6..8)
            // float  unknown2  (8..12)
            // uint32 numBeats  (12..16)
            // uint16 meterDen  (16..18)
            // uint16 meterNum  (18..20)
            // float  tempo     (20..24)
            uint8_t acidBuf[24] = {};
            if (stream.read(acidBuf, 24) == 24)
            {
                uint32_t typeFlags = 0;
                uint16_t rootNote = 0;
                float tempo = 0.0f;
                std::memcpy(&typeFlags, acidBuf, 4);
                std::memcpy(&rootNote, acidBuf + 4, 2);
                std::memcpy(&tempo, acidBuf + 20, 4);

                if (std::isfinite(tempo) && tempo >= 45.0f && tempo <= 240.0f && (typeFlags & 0x01) == 0)
                    outAcidBpm = std::round(static_cast<double>(tempo) * 100.0) / 100.0;

                if (rootNote >= 12 && rootNote <= 127 && (typeFlags & 0x02) != 0)
                    outRootPitchClass = static_cast<int>(rootNote % 12);
            }
        }
        else if (std::memcmp(chunkId, "smpl", 4) == 0 && chunkSize >= 36)
        {
            // Sampler chunk layout: dwMIDIUnityNote is at byte offset 12
            uint8_t smplBuf[36] = {};
            if (stream.read(smplBuf, 36) == 36)
            {
                uint32_t midiUnityNote = 0;
                std::memcpy(&midiUnityNote, smplBuf + 12, 4);
                if (midiUnityNote >= 12 && midiUnityNote <= 127 && !outRootPitchClass.has_value())
                    outRootPitchClass = static_cast<int>(midiUnityNote % 12);
            }
        }

        if (nextChunkPos <= stream.getPosition() || !stream.setPosition(nextChunkPos))
            break;
    }

    return foundFmt && foundData && outTotalFrames > 0;
}

std::optional<double> MetadataParser::inferBpmFromDuration(double durationSec)
{
    // PRD Section 3.3C: Duration-to-Bar Fallback Heuristic
    // T = Total Samples / Sample Rate
    // BPM_calc = (240 * N) / T for N in {1, 2, 4, 8, 16, 32}
    // Valid if 70 <= BPM_calc <= 180 within a 1.5% rounding margin of an integer.
    if (durationSec < 1.30 || durationSec > 120.0)
        return std::nullopt;

    static constexpr int kBarCounts[] = { 1, 2, 4, 8, 16, 32 };
    double bestBpm = 0.0;
    double bestError = 1.0;

    for (int nBars : kBarCounts)
    {
        double bpmCalc = (240.0 * static_cast<double>(nBars)) / durationSec;
        if (bpmCalc >= 70.0 && bpmCalc <= 180.0)
        {
            double nearestInt = std::round(bpmCalc);
            double relError = std::abs(bpmCalc - nearestInt) / nearestInt;
            if (relError <= 0.015 && relError < bestError)
            {
                bestError = relError;
                bestBpm = nearestInt;
            }
        }
    }

    if (bestBpm > 0.0)
        return bestBpm;

    return std::nullopt;
}

SampleType MetadataParser::classifySampleType(const juce::String& fileName,
                                              const juce::String& folderPath,
                                              double durationSec,
                                              bool hasExplicitBpm)
{
    auto combined = (fileName + " " + folderPath).toLowerCase();

    if (combined.contains("loop") || combined.contains("stem") ||
        combined.contains("breaks") || combined.contains("groove") ||
        combined.contains("progression"))
    {
        return SampleType::Loop;
    }

    if (combined.contains("oneshot") || combined.contains("one-shot") ||
        combined.contains("one shot") || combined.contains("1shot") ||
        combined.contains("shots") || combined.contains("single hit"))
    {
        return SampleType::OneShot;
    }

    if (durationSec > 0.0 && durationSec < 1.25 && !hasExplicitBpm)
        return SampleType::OneShot;

    if (!hasExplicitBpm && durationSec < 2.2)
    {
        if (combined.contains("kick") || combined.contains("snare") ||
            combined.contains("clap") || combined.contains("hat") ||
            combined.contains("cymbal") || combined.contains("crash") ||
            combined.contains("tom") || combined.contains("rim") ||
            combined.contains("stab") || combined.contains("hit"))
        {
            return SampleType::OneShot;
        }
    }

    return SampleType::Loop;
}

bool MetadataParser::parseFile(const juce::File& file,
                               const juce::File& libraryRoot,
                               SampleRecord& outRecord)
{
    if (!isSupportedAudioFile(file) || isCloudOnlyFile(file))
        return false;

    outRecord = SampleRecord{};
    outRecord.filePath = file.getFullPathName();
    outRecord.fileName = file.getFileName();
    outRecord.parentFolder = file.getParentDirectory().getFileName();
    outRecord.mtime = file.getLastModificationTime().toMilliseconds();
    outRecord.fileSize = file.getSize();

    // Determine top-level Genre / Category folder relative to libraryRoot
    if (libraryRoot.isDirectory() && file.isAChildOf(libraryRoot))
    {
        auto relPath = file.getRelativePathFrom(libraryRoot).replaceCharacter('\\', '/');
        int firstSlash = relPath.indexOfChar('/');
        if (firstSlash > 0)
            outRecord.genreFolder = relPath.substring(0, firstSlash);
        else
            outRecord.genreFolder = "Root";
    }
    else
    {
        outRecord.genreFolder = outRecord.parentFolder;
    }

    // Read audio duration, sampleRate, channels, and optional WAV chunks
    int64_t totalFrames = 0;
    std::optional<double> headerBpm;
    std::optional<int> headerRootPc;

    bool audioHeaderOk = false;
    if (file.getFileExtension().equalsIgnoreCase(".wav"))
    {
        audioHeaderOk = parseWavChunks(file,
                                       outRecord.sampleRate,
                                       outRecord.channels,
                                       totalFrames,
                                       headerBpm,
                                       headerRootPc);
    }

    if (!audioHeaderOk)
    {
        std::unique_ptr<juce::AudioFormatReader> reader(formatManager.createReaderFor(file));
        if (reader != nullptr && reader->sampleRate > 0.0 && reader->lengthInSamples > 0)
        {
            outRecord.sampleRate = static_cast<int>(reader->sampleRate);
            outRecord.channels = static_cast<int>(reader->numChannels);
            totalFrames = reader->lengthInSamples;
            audioHeaderOk = true;
        }
    }

    if (!audioHeaderOk || outRecord.sampleRate <= 0 || totalFrames <= 0)
        return false;

    outRecord.durationSec = static_cast<double>(totalFrames) / static_cast<double>(outRecord.sampleRate);

    // Stage 1: Regex Tokenizer (Filename + Immediate Parent Folder + Grandparent Kit Folder)
    std::optional<double> regexBpm;
    std::optional<int> regexRoot;
    ScaleMode regexMode = ScaleMode::Unknown;

    juce::String parentContext = outRecord.parentFolder;
    auto grandParent = file.getParentDirectory().getParentDirectory();
    if (grandParent != libraryRoot && grandParent.getFileName().isNotEmpty())
        parentContext += " " + grandParent.getFileName();

    parseRegexFromNameAndFolder(file.getFileNameWithoutExtension(),
                                parentContext,
                                regexBpm,
                                regexRoot,
                                regexMode);

    bool hasExplicitBpm = regexBpm.has_value();

    if (regexRoot.has_value())
    {
        outRecord.rootPitchClass = regexRoot;
        outRecord.mode = regexMode;
        outRecord.source = MetadataSource::Regex;
    }
    else
    {
        // Ancestor directory key fallback (e.g. Kit_02_(Key_C#), Nu Disco Basslines/A, 110 BPM G#m)
        juce::File dir = file.getParentDirectory();
        while (dir.exists() && dir != libraryRoot && dir != dir.getParentDirectory())
        {
            std::optional<int> dirRoot;
            ScaleMode dirMode = ScaleMode::Unknown;
            if (parseKeyFromFolder(dir.getFileName(), dirRoot, dirMode) && dirRoot.has_value())
            {
                outRecord.rootPitchClass = dirRoot;
                outRecord.mode = dirMode;
                if (outRecord.source == MetadataSource::Unknown)
                    outRecord.source = MetadataSource::Regex;
                break;
            }
            dir = dir.getParentDirectory();
        }
    }
    if (regexBpm.has_value())
    {
        outRecord.bpm = regexBpm;
        outRecord.source = MetadataSource::Regex;
    }

    // Stage 2: Ableton .asd Companion Parser (if BPM still unresolved)
    if (!outRecord.bpm.has_value())
    {
        juce::File asdFile(file.getFullPathName() + ".asd");
        std::optional<double> asdBpm;
        if (parseAbletonAsdFile(asdFile, asdBpm) && asdBpm.has_value())
        {
            outRecord.bpm = asdBpm;
            hasExplicitBpm = true;
            if (outRecord.source == MetadataSource::Unknown)
                outRecord.source = MetadataSource::Asd;
        }
    }

    // Stage 3: Audio Header Parser (ACIDizer / SMPL)
    if (!outRecord.bpm.has_value() && headerBpm.has_value())
    {
        outRecord.bpm = headerBpm;
        hasExplicitBpm = true;
        if (outRecord.source == MetadataSource::Unknown)
            outRecord.source = MetadataSource::Header;
    }
    if (!outRecord.rootPitchClass.has_value() && headerRootPc.has_value())
    {
        outRecord.rootPitchClass = headerRootPc;
        if (outRecord.source == MetadataSource::Unknown)
            outRecord.source = MetadataSource::Header;
    }

    // Classify Loop vs. One-Shot
    outRecord.sampleType = classifySampleType(outRecord.fileName,
                                              parentContext,
                                              outRecord.durationSec,
                                              hasExplicitBpm);

    // Stage 4: Bar/Duration Heuristic Estimator (only for Loops)
    if (!outRecord.bpm.has_value() && outRecord.sampleType == SampleType::Loop)
    {
        auto inferred = inferBpmFromDuration(outRecord.durationSec);
        if (inferred.has_value())
        {
            outRecord.bpm = inferred;
            if (outRecord.source == MetadataSource::Unknown)
                outRecord.source = MetadataSource::Inferred;
        }
    }

    return true;
}

} // namespace castingcouch
