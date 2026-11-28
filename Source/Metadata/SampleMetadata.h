#pragma once

#include <JuceHeader.h>
#include <optional>
#include <string>
#include <vector>

namespace castingcouch
{

enum class ScaleMode
{
    Unknown = 0,
    Major,
    Minor
};

enum class SampleType
{
    Loop = 0,
    OneShot
};

enum class MetadataSource
{
    Unknown = 0,
    Regex,
    Asd,
    Header,
    Inferred
};

enum class KeyScope
{
    SameModeOnly = 0,     // e.g. target D minor -> strictly minor loops only (excludes unflagged mode 'D')
    SameModeAndUnflagged, // e.g. target D minor -> D minor + unflagged 'D' (excludes explicit D major)
    MajorAndMinor,        // e.g. target D minor -> D minor, D major, and unflagged 'D'
    AtonalOnly            // No key detected: drum breaks, percussion, FX
};

struct SampleRecord
{
    int64_t id = 0;
    juce::String filePath;
    juce::String fileName;
    juce::String parentFolder;
    juce::String genreFolder;

    std::optional<int> rootPitchClass; // 0 = C, 1 = C#, ..., 11 = B (nullopt if unpitched)
    ScaleMode mode = ScaleMode::Unknown;
    std::optional<double> bpm;

    SampleType sampleType = SampleType::Loop;
    MetadataSource source = MetadataSource::Unknown;

    double durationSec = 0.0;
    int sampleRate = 44100;
    int channels = 2;
    int64_t mtime = 0;
    int64_t fileSize = 0;

    // Populated dynamically during harmonic proximity search
    int calculatedSemitoneShift = 0;
    bool isRelativeMatch = false;
};

struct HarmonicQuery
{
    juce::String searchText;
    juce::String genreFilter; // Empty or "All" means all genres

    bool filterByKey = true;
    int targetRootPitchClass = 2; // Default: D (2)
    ScaleMode targetMode = ScaleMode::Minor;
    int maxSemitoneDistance = 2;  // 0 to 6
    KeyScope keyScope = KeyScope::SameModeOnly;

    bool filterByBpm = true;
    double targetBpm = 124.0;
    double bpmTolerancePercent = 30.0; // strict +/- % window around targetBpm (no half/double time)

    int sampleTypeFilter = 1; // 0 = All, 1 = Loops Only, 2 = One-Shots Only
    int maxResults = 25000;
};

struct PitchUtils
{
    static juce::String pitchClassToString(int pc, bool preferFlats = false)
    {
        if (pc < 0)
            return "Any";

        static const char* sharps[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        static const char* flats[12]  = { "C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B" };
        int normalized = ((pc % 12) + 12) % 12;
        return preferFlats ? flats[normalized] : sharps[normalized];
    }

    static juce::String formatKey(std::optional<int> rootPc, ScaleMode mode)
    {
        if (!rootPc.has_value() || *rootPc < 0)
            return "None";

        juce::String s = pitchClassToString(*rootPc);
        if (mode == ScaleMode::Minor)
            s += " min";
        else if (mode == ScaleMode::Major)
            s += " maj";
        return s;
    }

    static int parseNoteName(const juce::String& noteStr)
    {
        auto s = noteStr.trim().toUpperCase();
        if (s.isEmpty())
            return -1;

        int base = -1;
        switch (s[0])
        {
            case 'C': base = 0; break;
            case 'D': base = 2; break;
            case 'E': base = 4; break;
            case 'F': base = 5; break;
            case 'G': base = 7; break;
            case 'A': base = 9; break;
            case 'B': base = 11; break;
            default: return -1;
        }

        if (s.length() >= 2)
        {
            if (s[1] == '#')
                base = (base + 1) % 12;
            else if (s[1] == 'B') // flat (since uppercase)
                base = (base + 11) % 12;
        }
        return base;
    }

    // Minimal pitch distance window [-6, +5] per PRD Section 4.2
    static int minimalSemitoneDistance(int targetRoot, int sourceRoot)
    {
        int delta = ((targetRoot - sourceRoot) % 12 + 12) % 12;
        return (delta > 5) ? (delta - 12) : delta;
    }

    // Evaluates whether a sample matches the key scope and computes its auto-transpose shift.
    // SameModeOnly : root within tolerance AND (mode == target OR mode unknown)
    // MajorAndMinor: root within tolerance, any mode (parallel major/minor, e.g. D min + D maj)
    // AtonalOnly   : no root detected (drum breaks, percussion, FX) -> shift 0
    static bool evaluateKeyScope(std::optional<int> sampleRoot,
                                 ScaleMode sampleMode,
                                 int targetRoot,
                                 ScaleMode targetMode,
                                 int maxSemitoneDistance,
                                 KeyScope scope,
                                 int& outSemitoneShift)
    {
        outSemitoneShift = 0;

        if (targetRoot < 0)
            return true;

        if (scope == KeyScope::AtonalOnly)
            return !sampleRoot.has_value();

        if (!sampleRoot.has_value())
            return false;

        if (scope == KeyScope::SameModeOnly)
        {
            // Strict: only include samples explicitly matching target mode (no unknown/root-only "D")
            if (sampleMode != targetMode)
                return false;
        }
        else if (scope == KeyScope::SameModeAndUnflagged)
        {
            // Target mode or unflagged root-only "D", but not the explicit opposite mode
            if (sampleMode != targetMode && sampleMode != ScaleMode::Unknown)
                return false;
        }

        int dist = minimalSemitoneDistance(targetRoot, *sampleRoot);
        if (std::abs(dist) > maxSemitoneDistance)
            return false;

        outSemitoneShift = dist;
        return true;
    }
};

} // namespace castingcouch
