#include "StemSeparator.h"

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

namespace castingcouch
{

StemSeparator::StemSeparator()
    : juce::Thread("CastingCouch_StemSeparator")
{
}

StemSeparator::~StemSeparator()
{
    shutdown();
}

juce::File StemSeparator::getSeparatorRoot()
{
    auto localAppData = juce::File::getSpecialLocation(juce::File::windowsLocalAppData);
    return localAppData.getChildFile("TalentScout").getChildFile("separator");
}

juce::File StemSeparator::findWorkerScript()
{
    auto localAppData = juce::File::getSpecialLocation(juce::File::windowsLocalAppData);
    const juce::File candidates[] = {
        localAppData.getChildFile("Programs").getChildFile("TalentScout").getChildFile("Separator").getChildFile("stem_worker.py"),
        getSeparatorRoot().getChildFile("stem_worker.py"),
        juce::File::getSpecialLocation(juce::File::globalApplicationsDirectory).getChildFile("TalentScout").getChildFile("Separator").getChildFile("stem_worker.py"),
        juce::File("E:\\Github\\TalentScout\\TalentScout\\Separator\\stem_worker.py")
    };

    for (const auto& f : candidates)
    {
        if (f.existsAsFile())
            return f;
    }
    return {};
}

bool StemSeparator::isInstalled()
{
#if JUCE_WINDOWS
    auto root = getSeparatorRoot();
    auto pythonExe = root.getChildFile("venv").getChildFile("Scripts").getChildFile("python.exe");
    auto modelsDir = root.getChildFile("models");
    auto workerScript = findWorkerScript();

    return pythonExe.existsAsFile() && modelsDir.isDirectory() && workerScript.existsAsFile();
#else
    return false;
#endif
}

juce::String StemSeparator::getStatusText() const
{
    const juce::ScopedLock sl(statusLock);
    return statusText;
}

void StemSeparator::setStatus(const juce::String& text)
{
    const juce::ScopedLock sl(statusLock);
    statusText = text;
}

void StemSeparator::separateAsync(const SampleRecord& source, StemOption option, CompletionCallback onComplete)
{
    if (!isInstalled())
    {
        if (onComplete)
        {
            juce::MessageManager::callAsync([cb = std::move(onComplete)]()
            {
                cb(false, {}, "TalentScout stem separator is not installed.");
            });
        }
        return;
    }

    {
        const juce::ScopedLock sl(queueLock);
        jobQueue.push_back(Job { source, option, std::move(onComplete) });
    }

    busy.store(true, std::memory_order_relaxed);
    if (!isThreadRunning())
        startThread(juce::Thread::Priority::low);

    wakeEvent.signal();
}

void StemSeparator::shutdown()
{
    signalThreadShouldExit();
    wakeEvent.signal();
    stopWorkerProcess();
    stopThread(5000);
}

void StemSeparator::run()
{
    while (!threadShouldExit())
    {
        Job job;
        bool hasJob = false;
        {
            const juce::ScopedLock sl(queueLock);
            if (!jobQueue.empty())
            {
                job = std::move(jobQueue.front());
                jobQueue.pop_front();
                hasJob = true;
            }
        }

        if (!hasJob)
        {
            busy.store(false, std::memory_order_relaxed);
            setStatus({});
            wakeEvent.wait(500);
            continue;
        }

        busy.store(true, std::memory_order_relaxed);
        processJob(job);
    }

    stopWorkerProcess();
    busy.store(false, std::memory_order_relaxed);
    setStatus({});
}

bool StemSeparator::ensureWorkerStarted()
{
#if JUCE_WINDOWS
    if (processHandle != nullptr)
    {
        DWORD exitCode = 0;
        if (GetExitCodeProcess(static_cast<HANDLE>(processHandle), &exitCode) && exitCode == STILL_ACTIVE)
        {
            if (workerReady)
                return true;
        }
        else
        {
            stopWorkerProcess();
        }
    }

    auto root = getSeparatorRoot();
    auto pythonExe = root.getChildFile("venv").getChildFile("Scripts").getChildFile("python.exe");
    auto modelsDir = root.getChildFile("models");
    auto binDir = root.getChildFile("bin");
    auto workerScript = findWorkerScript();

    if (!pythonExe.existsAsFile() || !modelsDir.isDirectory() || !workerScript.existsAsFile())
        return false;

    SECURITY_ATTRIBUTES sa {};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    sa.lpSecurityDescriptor = nullptr;

    HANDLE stdinRead = nullptr, stdinWrite = nullptr;
    HANDLE stdoutRead = nullptr, stdoutWrite = nullptr;

    if (!CreatePipe(&stdinRead, &stdinWrite, &sa, 0))
        return false;
    SetHandleInformation(stdinWrite, HANDLE_FLAG_INHERIT, 0);

    if (!CreatePipe(&stdoutRead, &stdoutWrite, &sa, 0))
    {
        CloseHandle(stdinRead);
        CloseHandle(stdinWrite);
        return false;
    }
    SetHandleInformation(stdoutRead, HANDLE_FLAG_INHERIT, 0);

    // Redirect stderr to a log file so stderr logging never mixes with stdout JSON lines
    auto logDir = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory).getChildFile("CastingCouch");
    logDir.createDirectory();
    auto logFile = logDir.getChildFile("separator.log");
    HANDLE stderrWrite = CreateFileW(
        logFile.getFullPathName().toWideCharPointer(),
        GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        &sa,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (stderrWrite == INVALID_HANDLE_VALUE)
        stderrWrite = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);

    STARTUPINFOW si {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = stdinRead;
    si.hStdOutput = stdoutWrite;
    si.hStdError = stderrWrite;

    juce::String cmdLine = "\"" + pythonExe.getFullPathName() + "\" -I -u \"" + workerScript.getFullPathName()
                         + "\" --models \"" + modelsDir.getFullPathName() + "\"";
    if (binDir.isDirectory())
        cmdLine += " --bin \"" + binDir.getFullPathName() + "\"";

    std::wstring cmdBuf = cmdLine.toWideCharPointer();
    std::wstring workDir = root.getFullPathName().toWideCharPointer();

    PROCESS_INFORMATION pi {};
    BOOL ok = CreateProcessW(
        nullptr,
        cmdBuf.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        workDir.c_str(),
        &si,
        &pi);

    CloseHandle(stdinRead);
    CloseHandle(stdoutWrite);
    if (stderrWrite != INVALID_HANDLE_VALUE && stderrWrite != nullptr)
        CloseHandle(stderrWrite);

    if (!ok)
    {
        CloseHandle(stdinWrite);
        CloseHandle(stdoutRead);
        return false;
    }

    CloseHandle(pi.hThread);
    processHandle = pi.hProcess;
    stdinWriteHandle = stdinWrite;
    stdoutReadHandle = stdoutRead;
    stdoutBuffer.clear();
    workerReady = false;

    setStatus("Starting stem separator...");

    juce::String line;
    while (!threadShouldExit() && readLineFromWorker(line))
    {
        auto parsed = juce::JSON::parse(line);
        if (auto* obj = parsed.getDynamicObject())
        {
            juce::String ev = obj->getProperty("event").toString();
            if (ev == "status")
            {
                setStatus("Stem separator: " + obj->getProperty("text").toString() + "...");
            }
            else if (ev == "ready")
            {
                workerReady = true;
                return true;
            }
            else if (ev == "failed")
            {
                stopWorkerProcess();
                return false;
            }
        }
    }

    stopWorkerProcess();
    return false;
#else
    return false;
#endif
}

void StemSeparator::stopWorkerProcess()
{
#if JUCE_WINDOWS
    workerReady = false;

    // Closing stdin signals stem_worker.py to exit cleanly
    if (stdinWriteHandle != nullptr)
    {
        CloseHandle(static_cast<HANDLE>(stdinWriteHandle));
        stdinWriteHandle = nullptr;
    }

    if (stdoutReadHandle != nullptr)
    {
        CloseHandle(static_cast<HANDLE>(stdoutReadHandle));
        stdoutReadHandle = nullptr;
    }

    if (processHandle != nullptr)
    {
        HANDLE proc = static_cast<HANDLE>(processHandle);
        if (WaitForSingleObject(proc, 1500) == WAIT_TIMEOUT)
            TerminateProcess(proc, 0);
        CloseHandle(proc);
        processHandle = nullptr;
    }
#endif
}

bool StemSeparator::writeLineToWorker(const juce::String& line)
{
#if JUCE_WINDOWS
    if (stdinWriteHandle == nullptr)
        return false;

    auto utf8 = line.toUTF8();
    const char* ptr = utf8.getAddress();
    DWORD remaining = static_cast<DWORD>(std::strlen(ptr));

    while (remaining > 0)
    {
        DWORD written = 0;
        if (!WriteFile(static_cast<HANDLE>(stdinWriteHandle), ptr, remaining, &written, nullptr) || written == 0)
            return false;
        ptr += written;
        remaining -= written;
    }
    return true;
#else
    juce::ignoreUnused(line);
    return false;
#endif
}

bool StemSeparator::readLineFromWorker(juce::String& outLine)
{
#if JUCE_WINDOWS
    if (stdoutReadHandle == nullptr)
        return false;

    HANDLE pipe = static_cast<HANDLE>(stdoutReadHandle);

    while (!threadShouldExit())
    {
        auto nlPos = stdoutBuffer.find('\n');
        if (nlPos != std::string::npos)
        {
            std::string raw = stdoutBuffer.substr(0, nlPos);
            stdoutBuffer.erase(0, nlPos + 1);
            if (!raw.empty() && raw.back() == '\r')
                raw.pop_back();
            outLine = juce::String::fromUTF8(raw.c_str());
            return true;
        }

        DWORD avail = 0;
        if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &avail, nullptr))
            return false; // pipe closed

        if (avail == 0)
        {
            juce::Thread::sleep(40);
            continue;
        }

        char buf[4096];
        DWORD toRead = std::min<DWORD>(avail, sizeof(buf));
        DWORD bytesRead = 0;
        if (!ReadFile(pipe, buf, toRead, &bytesRead, nullptr) || bytesRead == 0)
            return false;

        stdoutBuffer.append(buf, bytesRead);
    }
#else
    juce::ignoreUnused(outLine);
#endif
    return false;
}

void StemSeparator::processJob(const Job& job)
{
    auto notify = [&job](bool ok, const SampleRecord& rec, const juce::String& err)
    {
        if (job.onComplete)
        {
            auto cb = job.onComplete;
            juce::MessageManager::callAsync([cb, ok, rec, err]() { cb(ok, rec, err); });
        }
    };

    juce::File srcFile(job.source.filePath);
    if (!srcFile.existsAsFile())
    {
        notify(false, {}, "Source audio file not found:\n" + job.source.filePath);
        return;
    }

    if (!ensureWorkerStarted())
    {
        notify(false, {}, "Could not start TalentScout stem separator. Check separator.log for details.");
        return;
    }

    setStatus("Separating [" + StemOptions::displayName(job.option) + "]: " + srcFile.getFileName() + "...");

    // Decode source audio and write a 32-bit float temp WAV (3x repeated for loops so boundaries are seamless)
    juce::AudioFormatManager fmtMgr;
    fmtMgr.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader(fmtMgr.createReaderFor(srcFile));
    if (reader == nullptr || reader->lengthInSamples <= 0)
    {
        notify(false, {}, "Failed to decode source audio:\n" + srcFile.getFullPathName());
        return;
    }

    const int srcFrames = static_cast<int>(reader->lengthInSamples);
    const double srcRate = reader->sampleRate > 0.0 ? reader->sampleRate : 44100.0;
    const int srcCh = static_cast<int>(reader->numChannels);

    juce::AudioBuffer<float> srcBuf(2, srcFrames);
    if (srcCh >= 2)
    {
        reader->read(&srcBuf, 0, srcFrames, 0, true, true);
    }
    else
    {
        reader->read(&srcBuf, 0, srcFrames, 0, true, false);
        srcBuf.copyFrom(1, 0, srcBuf, 0, 0, srcFrames);
    }

    const bool isLoop = (job.source.sampleType == SampleType::Loop);
    const int repeats = isLoop ? 3 : 1;
    const int loopStart = isLoop ? srcFrames : 0;

    juce::AudioBuffer<float> workBuf(2, srcFrames * repeats);
    for (int r = 0; r < repeats; ++r)
    {
        workBuf.copyFrom(0, r * srcFrames, srcBuf, 0, 0, srcFrames);
        workBuf.copyFrom(1, r * srcFrames, srcBuf, 1, 0, srcFrames);
    }

    const int reqId = nextRequestId++;
    juce::File tempIn = juce::File::getSpecialLocation(juce::File::tempDirectory)
                            .getChildFile("cc_stem_" + juce::String(reqId) + ".wav");
    if (tempIn.existsAsFile())
        tempIn.deleteFile();

    {
        std::unique_ptr<juce::FileOutputStream> outStream(tempIn.createOutputStream());
        if (outStream == nullptr || !outStream->openedOk())
        {
            notify(false, {}, "Could not create temporary input file for stem separation.");
            return;
        }

        juce::WavAudioFormat wavFormat;
        std::unique_ptr<juce::AudioFormatWriter> writer(
            wavFormat.createWriterFor(outStream.get(), srcRate, 2, 32, {}, 0));
        if (writer == nullptr)
        {
            notify(false, {}, "Could not create WAV writer for stem separation.");
            return;
        }
        outStream.release();
        writer->writeFromAudioSampleBuffer(workBuf, 0, workBuf.getNumSamples());
    }

    juce::String outName = srcFile.getFileNameWithoutExtension()
                         + " - [" + StemOptions::displayName(job.option) + " Stem].wav";
    juce::File outFile = srcFile.getParentDirectory().getChildFile(outName);

    auto* reqObj = new juce::DynamicObject();
    reqObj->setProperty("id", reqId);
    reqObj->setProperty("input", tempIn.getFullPathName());
    reqObj->setProperty("loop_start", static_cast<juce::int64>(loopStart));
    reqObj->setProperty("loop_frames", static_cast<juce::int64>(srcFrames));
    auto* outsObj = new juce::DynamicObject();
    outsObj->setProperty(StemOptions::workerName(job.option), outFile.getFullPathName());
    reqObj->setProperty("outputs", juce::var(outsObj));

    juce::String jsonLine = juce::JSON::toString(juce::var(reqObj), true) + "\n";

    bool ok = false;
    juce::String errorMsg = "Stem worker disconnected unexpectedly.";

    if (writeLineToWorker(jsonLine))
    {
        juce::String respLine;
        while (!threadShouldExit() && readLineFromWorker(respLine))
        {
            auto parsed = juce::JSON::parse(respLine);
            if (auto* obj = parsed.getDynamicObject())
            {
                if (static_cast<int>(obj->getProperty("id")) == reqId)
                {
                    ok = static_cast<bool>(obj->getProperty("ok"));
                    if (!ok)
                        errorMsg = obj->getProperty("error").toString();
                    break;
                }
            }
        }
    }
    else
    {
        stopWorkerProcess();
    }

    tempIn.deleteFile();

    if (!ok || !outFile.existsAsFile())
    {
        notify(false, {}, errorMsg);
        return;
    }

    SampleRecord outRec;
    outRec.filePath = outFile.getFullPathName();
    outRec.fileName = outFile.getFileName();
    outRec.parentFolder = outFile.getParentDirectory().getFileName();
    outRec.genreFolder = job.source.genreFolder;
    outRec.bpm = job.source.bpm;
    outRec.sampleType = job.source.sampleType;
    outRec.source = job.source.source;
    outRec.durationSec = static_cast<double>(srcFrames) / srcRate;
    outRec.sampleRate = static_cast<int>(srcRate);
    outRec.channels = 2;
    outRec.mtime = outFile.getLastModificationTime().toMilliseconds();
    outRec.fileSize = outFile.getSize();

    if (StemOptions::isAtonal(job.option))
    {
        outRec.rootPitchClass.reset();
        outRec.mode = ScaleMode::Unknown;
    }
    else
    {
        outRec.rootPitchClass = job.source.rootPitchClass;
        outRec.mode = job.source.mode;
    }

    notify(true, outRec, {});
}

} // namespace castingcouch
