#pragma once

#include "SampleDatabase.h"
#include "../Metadata/MetadataParser.h"
#include <atomic>
#include <functional>

namespace castingcouch
{

class LibraryScanner : private juce::Thread
{
public:
    LibraryScanner(SampleDatabase& database);
    ~LibraryScanner() override;

    void startScan(const juce::File& rootFolder, bool forceReindex = false, bool gentleBackground = false);
    void stopScan();
    void updateStatusFromDatabase();

    bool isScanning() const noexcept { return scanning.load(std::memory_order_relaxed); }
    int getFilesDiscovered() const noexcept { return filesDiscovered.load(std::memory_order_relaxed); }
    int getFilesIndexed() const noexcept { return filesIndexed.load(std::memory_order_relaxed); }
    int getCloudFilesSkipped() const noexcept { return cloudSkipped.load(std::memory_order_relaxed); }
    juce::String getCurrentStatus() const;

    std::function<void()> onScanBatchCommitted;
    std::function<void()> onScanFinished;

private:
    void run() override;
    void scanDirectoryRecursive(const juce::File& dir,
                                const juce::File& rootDir,
                                const std::unordered_map<std::string, std::pair<int64_t, int64_t>>& existingMap,
                                std::vector<SampleRecord>& batchBuffer);

    SampleDatabase& db;
    MetadataParser parser;

    juce::File targetRoot;
    bool forceFullReindex = false;
    bool gentleMode = false;

    std::atomic<bool> scanning { false };
    std::atomic<int> filesDiscovered { 0 };
    std::atomic<int> filesIndexed { 0 };
    std::atomic<int> filesChangedOrAdded { 0 };
    std::atomic<int> cloudSkipped { 0 };

    mutable juce::CriticalSection statusLock;
    juce::String statusMessage { "Ready" };
};

} // namespace castingcouch
