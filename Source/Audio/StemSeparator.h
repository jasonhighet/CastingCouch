#pragma once

#include "../Metadata/SampleMetadata.h"
#include <atomic>
#include <deque>
#include <functional>

namespace castingcouch
{

enum class StemOption
{
    NoVocals = 0,
    NoDrums,
    DrumsOnly,
    BassOnly,
    VocalsOnly,
    OtherOnly
};

struct StemOptions
{
    static constexpr int kCount = 6;

    static const std::array<StemOption, kCount>& all()
    {
        static const std::array<StemOption, kCount> opts {
            StemOption::NoVocals,
            StemOption::NoDrums,
            StemOption::DrumsOnly,
            StemOption::BassOnly,
            StemOption::VocalsOnly,
            StemOption::OtherOnly
        };
        return opts;
    }

    static juce::String displayName(StemOption opt)
    {
        switch (opt)
        {
            case StemOption::NoVocals:   return "No Vocals";
            case StemOption::NoDrums:    return "No Drums";
            case StemOption::DrumsOnly:  return "Drums Only";
            case StemOption::BassOnly:   return "Bass Only";
            case StemOption::VocalsOnly: return "Vocals Only";
            case StemOption::OtherOnly:  return "Other Only";
        }
        return "Stem";
    }

    static juce::String workerName(StemOption opt)
    {
        switch (opt)
        {
            case StemOption::NoVocals:   return "no_vocals";
            case StemOption::NoDrums:    return "no_drums";
            case StemOption::DrumsOnly:  return "drums_only";
            case StemOption::BassOnly:   return "bass_only";
            case StemOption::VocalsOnly: return "vocals_only";
            case StemOption::OtherOnly:  return "other_only";
        }
        return "other_only";
    }

    static bool isAtonal(StemOption opt)
    {
        return opt == StemOption::DrumsOnly;
    }
};

/**
 * Wraps TalentScout's persistent Python GPU stem separation worker (stem_worker.py).
 * Lazily starts the worker on first request and keeps models warm in VRAM until shutdown.
 */
class StemSeparator : private juce::Thread
{
public:
    using CompletionCallback = std::function<void(bool ok, const SampleRecord& newRecord, const juce::String& error)>;

    StemSeparator();
    ~StemSeparator() override;

    static bool isInstalled();

    void separateAsync(const SampleRecord& source, StemOption option, CompletionCallback onComplete);
    void shutdown();

    bool isBusy() const noexcept { return busy.load(std::memory_order_relaxed); }
    juce::String getStatusText() const;

private:
    struct Job
    {
        SampleRecord source;
        StemOption option = StemOption::BassOnly;
        CompletionCallback onComplete;
    };

    void run() override;
    bool ensureWorkerStarted();
    void stopWorkerProcess();
    void processJob(const Job& job);
    void setStatus(const juce::String& text);
    bool writeLineToWorker(const juce::String& line);
    bool readLineFromWorker(juce::String& outLine);

    static juce::File getSeparatorRoot();
    static juce::File findWorkerScript();

    juce::CriticalSection queueLock;
    std::deque<Job> jobQueue;
    juce::WaitableEvent wakeEvent;

    mutable juce::CriticalSection statusLock;
    juce::String statusText;
    std::atomic<bool> busy { false };

    int nextRequestId = 1;
    bool workerReady = false;

    // Native Win32 process/pipe handles (kept opaque as void* to avoid polluting headers with windows.h)
    void* processHandle = nullptr;
    void* stdinWriteHandle = nullptr;
    void* stdoutReadHandle = nullptr;
    std::string stdoutBuffer;
};

} // namespace castingcouch
