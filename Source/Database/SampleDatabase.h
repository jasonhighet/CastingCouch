#pragma once

#include "../Metadata/SampleMetadata.h"
#include <atomic>
#include <unordered_map>
#include <utility>

struct sqlite3;

namespace castingcouch
{

class SampleDatabase
{
public:
    SampleDatabase();
    ~SampleDatabase();

    bool open(const juce::File& dbFile);
    void close();

    // Fast lookup of existing (mtime, fileSize) by full path to skip unchanged files
    std::unordered_map<std::string, std::pair<int64_t, int64_t>> getExistingFileMap();

    // Batch insert/update inside a single transaction
    bool upsertBatch(const std::vector<SampleRecord>& records);

    // Look up a single sample record by exact file path
    std::optional<SampleRecord> getSampleByFilePath(const juce::String& filePath);

    // Query all samples under a directory prefix
    std::vector<SampleRecord> getSamplesInDirectory(const juce::String& directoryPath);

    // Query samples with FTS5 + Harmonic Proximity + BPM + Genre + Loop/OneShot filters
    std::vector<SampleRecord> querySamples(const HarmonicQuery& query);

    // Returns distinct top-level genre folders in the indexed library
    juce::StringArray getGenreFolders();

    // Total number of indexed samples
    int getTotalSampleCount();

    // Delete a single sample record by file path
    bool deleteSampleByFilePath(const juce::String& filePath);

    // Clear all records
    void clearAll();

private:
    bool initializeSchema();

    sqlite3* db = nullptr;
    juce::CriticalSection dbLock;
    mutable std::atomic<int> cachedTotalCount { -1 };
};

} // namespace castingcouch
