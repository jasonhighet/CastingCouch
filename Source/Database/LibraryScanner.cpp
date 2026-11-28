#include "LibraryScanner.h"

namespace castingcouch
{

LibraryScanner::LibraryScanner(SampleDatabase& database)
    : juce::Thread("CastingCouch_LibraryScanner"),
      db(database)
{
}

LibraryScanner::~LibraryScanner()
{
    stopScan();
}

void LibraryScanner::startScan(const juce::File& rootFolder, bool forceReindex, bool gentleBackground)
{
    stopScan();

    targetRoot = rootFolder;
    forceFullReindex = forceReindex;
    gentleMode = gentleBackground;
    filesDiscovered.store(0, std::memory_order_relaxed);
    filesIndexed.store(0, std::memory_order_relaxed);
    filesChangedOrAdded.store(0, std::memory_order_relaxed);
    cloudSkipped.store(0, std::memory_order_relaxed);
    scanning.store(true, std::memory_order_relaxed);

    {
        const juce::ScopedLock sl(statusLock);
        if (gentleMode)
            statusMessage = juce::String(db.getTotalSampleCount()) + " samples (checking for new...)";
        else
            statusMessage = "Scanning " + rootFolder.getFileName() + "...";
    }

    startThread(gentleMode ? juce::Thread::Priority::background : juce::Thread::Priority::low);
}

void LibraryScanner::stopScan()
{
    if (isThreadRunning())
    {
        signalThreadShouldExit();
        stopThread(4000);
    }
    scanning.store(false, std::memory_order_relaxed);
}

void LibraryScanner::updateStatusFromDatabase()
{
    int totalInDb = db.getTotalSampleCount();
    const juce::ScopedLock sl(statusLock);
    statusMessage = juce::String(totalInDb) + " samples indexed";
}

juce::String LibraryScanner::getCurrentStatus() const
{
    const juce::ScopedLock sl(statusLock);
    return statusMessage;
}

void LibraryScanner::run()
{
    if (!targetRoot.isDirectory())
    {
        const juce::ScopedLock sl(statusLock);
        statusMessage = "Sample folder not found: " + targetRoot.getFullPathName();
        scanning.store(false, std::memory_order_relaxed);
        return;
    }

    std::unordered_map<std::string, std::pair<int64_t, int64_t>> existingMap;
    if (!forceFullReindex)
        existingMap = db.getExistingFileMap();

    std::vector<SampleRecord> batchBuffer;
    batchBuffer.reserve(256);

    scanDirectoryRecursive(targetRoot, targetRoot, existingMap, batchBuffer);

    if (!threadShouldExit() && !batchBuffer.empty())
    {
        db.upsertBatch(batchBuffer);
        batchBuffer.clear();
        if (!gentleMode && onScanBatchCommitted)
            juce::MessageManager::callAsync(onScanBatchCommitted);
    }

    int totalInDb = db.getTotalSampleCount();
    int skipped = cloudSkipped.load(std::memory_order_relaxed);
    {
        const juce::ScopedLock sl(statusLock);
        statusMessage = juce::String(totalInDb) + " samples indexed";
        if (skipped > 0)
            statusMessage += " (" + juce::String(skipped) + " cloud-only skipped)";
    }

    scanning.store(false, std::memory_order_relaxed);

    if (onScanFinished && (!gentleMode || filesChangedOrAdded.load(std::memory_order_relaxed) > 0))
        juce::MessageManager::callAsync(onScanFinished);
}

void LibraryScanner::scanDirectoryRecursive(
    const juce::File& dir,
    const juce::File& rootDir,
    const std::unordered_map<std::string, std::pair<int64_t, int64_t>>& existingMap,
    std::vector<SampleRecord>& batchBuffer)
{
    if (threadShouldExit())
        return;

    juce::RangedDirectoryIterator iter(
        dir,
        false,
        "*",
        juce::File::findFilesAndDirectories | juce::File::ignoreHiddenFiles);

    for (const auto& entry : iter)
    {
        if (threadShouldExit())
            return;

        const juce::File f = entry.getFile();

        if (entry.isDirectory())
        {
            auto folderName = f.getFileName();
            if (folderName.equalsIgnoreCase("Ableton Folder Info") ||
                folderName.equalsIgnoreCase("Ableton Project Info") ||
                folderName.startsWithChar('.'))
            {
                continue;
            }
            scanDirectoryRecursive(f, rootDir, existingMap, batchBuffer);
            continue;
        }

        if (!MetadataParser::isSupportedAudioFile(f))
            continue;

        int discovered = filesDiscovered.fetch_add(1, std::memory_order_relaxed) + 1;
        if (gentleMode && (discovered % 40 == 0))
            juce::Thread::sleep(2);

        // Check if file is a dehydrated OneDrive cloud placeholder before touching content
        if (MetadataParser::isCloudOnlyFile(f))
        {
            cloudSkipped.fetch_add(1, std::memory_order_relaxed);
            continue;
        }

        std::string fullPathStd = f.getFullPathName().toStdString();
        int64_t mtime = entry.getModificationTime().toMilliseconds();
        int64_t fsize = entry.getFileSize();

        auto it = existingMap.find(fullPathStd);
        if (it != existingMap.end())
        {
            if (it->second.first == mtime && it->second.second == fsize)
            {
                filesIndexed.fetch_add(1, std::memory_order_relaxed);
                continue;
            }
        }

        SampleRecord rec;
        if (parser.parseFile(f, rootDir, rec))
        {
            batchBuffer.push_back(std::move(rec));
            int indexed = filesIndexed.fetch_add(1, std::memory_order_relaxed) + 1;
            filesChangedOrAdded.fetch_add(1, std::memory_order_relaxed);

            if (gentleMode)
                juce::Thread::sleep(4);

            if (discovered % 50 == 0)
            {
                const juce::ScopedLock sl(statusLock);
                statusMessage = "Indexing: " + juce::String(indexed) + " / " +
                                juce::String(discovered) + " (" + f.getParentDirectory().getFileName() + ")";
            }

            if (batchBuffer.size() >= 250)
            {
                db.upsertBatch(batchBuffer);
                batchBuffer.clear();
                if (!gentleMode && onScanBatchCommitted)
                    juce::MessageManager::callAsync(onScanBatchCommitted);
                if (gentleMode)
                    juce::Thread::sleep(10);
            }
        }
    }
}

} // namespace castingcouch
