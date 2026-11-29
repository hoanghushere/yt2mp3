#include "core/PipelineController.h"
#include "core/BinaryLocator.h"
#include "core/PathUtils.h"
#include "core/UrlParser.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <system_error>
#include <utility>

namespace yt2mp3
{

namespace
{

namespace fs = std::filesystem;

void removeTempFileQuietly(const std::string& path) noexcept
{
    if (path.empty())
        return;
    std::error_code ec;
    fs::remove(pathFromUtf8(path), ec);
}

double elapsedMillisSince(std::chrono::steady_clock::time_point start) noexcept
{
    return std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - start).count();
}

bool isActiveStage(PipelineStage stage) noexcept
{
    return stage == PipelineStage::CheckingCache
        || stage == PipelineStage::Downloading
        || stage == PipelineStage::Analyzing;
}

} // namespace

PipelineController::PipelineController(const AppSettings& initialSettings)
    : cacheManager_(initialSettings.cacheDirectory)
    , threadPool_(juce::ThreadPoolOptions()
                      .withThreadName("YT2MP3 Pipeline")
                      .withNumberOfThreads(std::max(4, juce::SystemStats::getNumCpus())))
{
    if (initialSettings == AppSettings{})
    {
        settings_ = cacheManager_.loadSettings();
        if (!settings_.cacheDirectory.empty())
            cacheManager_.setCacheDirectory(settings_.cacheDirectory);
        else
            settings_.cacheDirectory = cacheManager_.getCacheDirectory();
    }
    else
    {
        settings_ = initialSettings;
        if (settings_.cacheDirectory.empty())
            settings_.cacheDirectory = cacheManager_.getCacheDirectory();
    }
}

PipelineController::~PipelineController()
{
    shutdown();
}

void PipelineController::setPreFileMutationCallback(PreFileMutationCallback cb)
{
    cacheManager_.setPreFileMutationCallback(std::move(cb));
}

void PipelineController::startFetch(const std::string& rawUrl, StatusCallback onStatus)
{
    if (shuttingDown_.load(std::memory_order_acquire))
        return;

    const ParsedYouTubeUrl parsed = parseYouTubeUrl(rawUrl);
    if (!parsed.valid)
    {
        activeGeneration_.fetch_add(1, std::memory_order_acq_rel);
        downloadService_.requestCancel();

        PipelineStatus err;
        err.stage = PipelineStage::Error;
        err.progress = 0.0f;
        err.statusMessage = "Invalid YouTube URL";
        err.errorMessage = "Please enter a valid YouTube URL (watch?v=, youtu.be/, shorts/, live/, or music.youtube.com).";

        {
            std::lock_guard<std::mutex> lock(statusMutex_);
            latestStatus_ = err;
            activeCallback_ = onStatus;
        }
        if (onStatus)
            onStatus(err);
        return;
    }

    const std::uint64_t myGen = activeGeneration_.fetch_add(1, std::memory_order_acq_rel) + 1;
    downloadService_.requestCancel();

    {
        std::lock_guard<std::mutex> lock(statusMutex_);
        activeCallback_ = onStatus;
    }

    PipelineStatus checking;
    checking.stage = PipelineStage::CheckingCache;
    checking.progress = 0.05f;
    checking.statusMessage = "Checking local cache...";
    emitStatusIfCurrent(myGen, checking, onStatus);

    threadPool_.addJob([this, myGen, parsed, onStatus]()
    {
        if (shuttingDown_.load(std::memory_order_acquire)
            || myGen != activeGeneration_.load(std::memory_order_acquire))
        {
            return;
        }

        const auto pipelineStart = std::chrono::steady_clock::now();

        // 1. O(1) Cache Lookup (< 30 ms fast path)
        if (const auto cachedOpt = cacheManager_.findByVideoId(parsed.videoId))
        {
            std::vector<PeakPair> cachedPeaks;
            if (cacheManager_.loadPeaks(cachedOpt->peaksPath, cachedPeaks))
            {
                cacheManager_.touchTrack(parsed.videoId);
                TrackRecord updatedRecord = *cachedOpt;
                if (const auto touched = cacheManager_.findByVideoId(parsed.videoId))
                    updatedRecord = *touched;

                PipelineStatus ready;
                ready.stage = PipelineStage::Ready;
                ready.progress = 1.0f;
                ready.title = updatedRecord.title;
                ready.statusMessage = "Ready (cached)";
                ready.cacheHit = true;
                ready.elapsedMs = elapsedMillisSince(pipelineStart);
                ready.record = std::move(updatedRecord);
                ready.peaks = std::move(cachedPeaks);
                emitStatusIfCurrent(myGen, ready, onStatus);
                return;
            }
        }

        // 2. Cache miss -> serialize single-pass DownloadService usage
        std::unique_lock<std::mutex> dlLock(downloadRunMutex_);
        if (shuttingDown_.load(std::memory_order_acquire)
            || myGen != activeGeneration_.load(std::memory_order_acquire))
        {
            return;
        }

        const AppSettings currentSettings = getSettings();
        const ResolvedBinaries binaries = locateBinaries(currentSettings);
        if (binaries.ytdlpPath.empty() || binaries.ffmpegPath.empty())
        {
            PipelineStatus err;
            err.stage = PipelineStage::Error;
            err.progress = 0.0f;
            err.statusMessage = "Missing required tools";
            err.errorMessage = binaries.diagnosticMessage;
            err.elapsedMs = elapsedMillisSince(pipelineStart);
            emitStatusIfCurrent(myGen, err, onStatus);
            return;
        }

        const std::string tempMp3Path = cacheManager_.makeTempMp3Path(parsed.videoId);
        const std::string peaksPath = cacheManager_.makePeaksPath(parsed.videoId);
        setActiveTempMp3Path(tempMp3Path);

        PipelineStatus downloadingInit;
        downloadingInit.stage = PipelineStage::Downloading;
        downloadingInit.progress = 0.10f;
        downloadingInit.statusMessage = "Fetching stream & title...";
        emitStatusIfCurrent(myGen, downloadingInit, onStatus);

        std::mutex titleMutex;
        std::string knownTitle;

        DownloadRequest dlReq;
        dlReq.canonicalUrl = parsed.canonicalUrl;
        dlReq.tempMp3Path = tempMp3Path;
        dlReq.ytdlpPath = binaries.ytdlpPath;
        dlReq.ffmpegPath = binaries.ffmpegPath;

        DownloadCallbacks dlCallbacks;
        dlCallbacks.onTitleReady = [this, myGen, &onStatus, &titleMutex, &knownTitle](const std::string& title)
        {
            if (shuttingDown_.load(std::memory_order_acquire)
                || myGen != activeGeneration_.load(std::memory_order_acquire))
            {
                return;
            }

            {
                std::lock_guard<std::mutex> lock(titleMutex);
                knownTitle = title;
            }

            PipelineStatus titleStatus;
            titleStatus.stage = PipelineStage::Downloading;
            titleStatus.progress = 0.18f;
            titleStatus.title = title;
            titleStatus.statusMessage = "Downloading audio...";
            emitStatusIfCurrent(myGen, titleStatus, onStatus);
        };

        dlCallbacks.onProgress = [this, myGen, &onStatus, &titleMutex, &knownTitle](float pct, const std::string& msg)
        {
            if (shuttingDown_.load(std::memory_order_acquire)
                || myGen != activeGeneration_.load(std::memory_order_acquire))
            {
                return;
            }

            std::string titleCopy;
            {
                std::lock_guard<std::mutex> lock(titleMutex);
                titleCopy = knownTitle;
            }

            PipelineStatus progStatus;
            progStatus.stage = PipelineStage::Downloading;
            progStatus.progress = 0.15f + 0.60f * std::clamp(pct, 0.0f, 1.0f);
            progStatus.title = std::move(titleCopy);
            progStatus.statusMessage = msg;
            emitStatusIfCurrent(myGen, progStatus, onStatus);
        };

        DownloadResult dlResult = downloadService_.downloadSinglePass(dlReq, dlCallbacks);
        dlLock.unlock();

        if (shuttingDown_.load(std::memory_order_acquire)
            || myGen != activeGeneration_.load(std::memory_order_acquire))
        {
            removeTempFileQuietly(tempMp3Path);
            clearActiveTempMp3Path(tempMp3Path);
            return;
        }

        if (dlResult.cancelled)
        {
            removeTempFileQuietly(tempMp3Path);
            clearActiveTempMp3Path(tempMp3Path);

            PipelineStatus cancelled;
            cancelled.stage = PipelineStage::Cancelled;
            cancelled.progress = 0.0f;
            cancelled.statusMessage = "Cancelled";
            cancelled.elapsedMs = elapsedMillisSince(pipelineStart);
            emitStatusIfCurrent(myGen, cancelled, onStatus);
            return;
        }

        if (!dlResult.success || dlResult.pcmMono22k.empty())
        {
            removeTempFileQuietly(tempMp3Path);
            clearActiveTempMp3Path(tempMp3Path);

            PipelineStatus err;
            err.stage = PipelineStage::Error;
            err.progress = 0.0f;
            err.statusMessage = "Download failed";
            err.errorMessage = dlResult.errorMessage;
            err.elapsedMs = elapsedMillisSince(pipelineStart);
            emitStatusIfCurrent(myGen, err, onStatus);
            return;
        }

        std::string resolvedTitle = dlResult.title;
        if (resolvedTitle.empty())
        {
            std::lock_guard<std::mutex> lock(titleMutex);
            resolvedTitle = knownTitle;
        }
        if (resolvedTitle.empty())
            resolvedTitle = "YouTube_" + parsed.videoId;

        // 3. Parallel Multi-Core DSP Analysis directly on in-memory 22050 Hz mono PCM
        PipelineStatus analyzing;
        analyzing.stage = PipelineStage::Analyzing;
        analyzing.progress = 0.80f;
        analyzing.title = resolvedTitle;
        analyzing.statusMessage = "Analyzing Waveform, BPM & Key...";
        emitStatusIfCurrent(myGen, analyzing, onStatus);

        AnalysisResult analysis = analysisService_.analyzePcmMono(
            dlResult.pcmMono22k,
            kAnalysisSampleRate,
            &threadPool_);

        // Release PCM buffer immediately once DSP analysis completes.
        dlResult.pcmMono22k.clear();
        dlResult.pcmMono22k.shrink_to_fit();

        if (shuttingDown_.load(std::memory_order_acquire)
            || myGen != activeGeneration_.load(std::memory_order_acquire))
        {
            removeTempFileQuietly(tempMp3Path);
            clearActiveTempMp3Path(tempMp3Path);
            return;
        }

        if (!analysis.success || analysis.peaks.size() != kWaveformBins)
        {
            removeTempFileQuietly(tempMp3Path);
            clearActiveTempMp3Path(tempMp3Path);

            PipelineStatus err;
            err.stage = PipelineStage::Error;
            err.progress = 0.0f;
            err.title = resolvedTitle;
            err.statusMessage = "Analysis failed";
            err.errorMessage = analysis.errorMessage.empty() ? "DSP analysis failed." : analysis.errorMessage;
            err.elapsedMs = elapsedMillisSince(pipelineStart);
            emitStatusIfCurrent(myGen, err, onStatus);
            return;
        }

        // 4. Atomic rename + .peaks + index.json commit
        TrackRecord draft;
        draft.videoId = parsed.videoId;
        draft.sourceUrl = parsed.canonicalUrl;
        draft.title = resolvedTitle;
        draft.peaksPath = peaksPath;
        draft.bpm = analysis.bpm;
        draft.keyStandard = analysis.key.standard;
        draft.keyCamelot = analysis.key.camelot;
        draft.durationSeconds = analysis.durationSeconds;
        draft.sampleRate = kAnalysisSampleRate;

        TrackRecord committed = cacheManager_.commitTrack(draft, tempMp3Path, analysis.peaks);
        clearActiveTempMp3Path(tempMp3Path);

        if (!committed.isValid())
        {
            removeTempFileQuietly(tempMp3Path);

            PipelineStatus err;
            err.stage = PipelineStage::Error;
            err.progress = 0.0f;
            err.title = resolvedTitle;
            err.statusMessage = "Cache write failed";
            err.errorMessage = "Could not finalize MP3 file in cache directory.";
            err.elapsedMs = elapsedMillisSince(pipelineStart);
            emitStatusIfCurrent(myGen, err, onStatus);
            return;
        }

        PipelineStatus ready;
        ready.stage = PipelineStage::Ready;
        ready.progress = 1.0f;
        ready.title = committed.title;
        ready.statusMessage = "Ready";
        ready.cacheHit = false;
        ready.elapsedMs = elapsedMillisSince(pipelineStart);
        ready.record = std::move(committed);
        ready.peaks = std::move(analysis.peaks);
        emitStatusIfCurrent(myGen, ready, onStatus);
    });
}

void PipelineController::loadCachedTrack(const std::string& videoId, StatusCallback onStatus)
{
    if (shuttingDown_.load(std::memory_order_acquire) || videoId.empty())
        return;

    const std::uint64_t myGen = activeGeneration_.fetch_add(1, std::memory_order_acq_rel) + 1;
    downloadService_.requestCancel();

    {
        std::lock_guard<std::mutex> lock(statusMutex_);
        activeCallback_ = onStatus;
    }

    threadPool_.addJob([this, myGen, videoId, onStatus]()
    {
        if (shuttingDown_.load(std::memory_order_acquire)
            || myGen != activeGeneration_.load(std::memory_order_acquire))
        {
            return;
        }

        const auto startClock = std::chrono::steady_clock::now();
        const auto cachedOpt = cacheManager_.findByVideoId(videoId);
        if (!cachedOpt.has_value())
        {
            PipelineStatus err;
            err.stage = PipelineStage::Error;
            err.progress = 0.0f;
            err.statusMessage = "Track missing";
            err.errorMessage = "Cached MP3 file no longer exists on disk.";
            err.elapsedMs = elapsedMillisSince(startClock);
            emitStatusIfCurrent(myGen, err, onStatus);
            return;
        }

        std::vector<PeakPair> peaks;
        cacheManager_.loadPeaks(cachedOpt->peaksPath, peaks);
        cacheManager_.touchTrack(videoId);

        TrackRecord updated = *cachedOpt;
        if (const auto touched = cacheManager_.findByVideoId(videoId))
            updated = *touched;

        PipelineStatus ready;
        ready.stage = PipelineStage::Ready;
        ready.progress = 1.0f;
        ready.title = updated.title;
        ready.statusMessage = "Ready (cached)";
        ready.cacheHit = true;
        ready.elapsedMs = elapsedMillisSince(startClock);
        ready.record = std::move(updated);
        ready.peaks = std::move(peaks);
        emitStatusIfCurrent(myGen, ready, onStatus);
    });
}

void PipelineController::updateTrackBpmMultiplier(const std::string& videoId,
                                                  double multiplier,
                                                  StatusCallback onStatus)
{
    if (shuttingDown_.load(std::memory_order_acquire) || videoId.empty() || multiplier <= 0.0)
        return;

    const std::uint64_t myGen = activeGeneration_.fetch_add(1, std::memory_order_acq_rel) + 1;

    {
        std::lock_guard<std::mutex> lock(statusMutex_);
        activeCallback_ = onStatus;
    }

    threadPool_.addJob([this, myGen, videoId, multiplier, onStatus]()
    {
        if (shuttingDown_.load(std::memory_order_acquire)
            || myGen != activeGeneration_.load(std::memory_order_acquire))
        {
            return;
        }

        const auto startClock = std::chrono::steady_clock::now();
        const auto currentOpt = cacheManager_.findByVideoId(videoId);
        if (!currentOpt.has_value() || currentOpt->bpm <= 0.0)
        {
            PipelineStatus err;
            err.stage = PipelineStage::Error;
            err.progress = 0.0f;
            err.statusMessage = "BPM update failed";
            err.errorMessage = "Track is unavailable or has no valid BPM.";
            emitStatusIfCurrent(myGen, err, onStatus);
            return;
        }

        const double newBpm = std::clamp(currentOpt->bpm * multiplier, 20.0, 400.0);
        const auto renamedOpt = cacheManager_.renameTrackForUpdatedBpm(videoId, newBpm);
        if (!renamedOpt.has_value())
        {
            PipelineStatus err;
            err.stage = PipelineStage::Error;
            err.progress = 0.0f;
            err.statusMessage = "Rename failed";
            err.errorMessage = "Could not rename MP3 file for updated BPM.";
            emitStatusIfCurrent(myGen, err, onStatus);
            return;
        }

        std::vector<PeakPair> peaks;
        {
            std::lock_guard<std::mutex> lock(statusMutex_);
            if (latestStatus_.record.videoId == videoId && latestStatus_.peaks.size() == kWaveformBins)
                peaks = latestStatus_.peaks;
        }
        if (peaks.empty())
            cacheManager_.loadPeaks(renamedOpt->peaksPath, peaks);

        PipelineStatus ready;
        ready.stage = PipelineStage::Ready;
        ready.progress = 1.0f;
        ready.title = renamedOpt->title;
        ready.statusMessage = "BPM updated";
        ready.cacheHit = true;
        ready.elapsedMs = elapsedMillisSince(startClock);
        ready.record = *renamedOpt;
        ready.peaks = std::move(peaks);
        emitStatusIfCurrent(myGen, ready, onStatus);
    });
}

void PipelineController::cancelCurrent()
{
    activeGeneration_.fetch_add(1, std::memory_order_acq_rel);
    downloadService_.requestCancel();

    StatusCallback callbackToNotify;
    PipelineStatus cancelledStatus;
    bool shouldNotify = false;

    {
        std::lock_guard<std::mutex> lock(statusMutex_);
        if (isActiveStage(latestStatus_.stage))
        {
            cancelledStatus.stage = PipelineStage::Cancelled;
            cancelledStatus.progress = 0.0f;
            cancelledStatus.title = latestStatus_.title;
            cancelledStatus.statusMessage = "Cancelled";
            latestStatus_ = cancelledStatus;
            callbackToNotify = activeCallback_;
            shouldNotify = static_cast<bool>(callbackToNotify);
        }
    }

    if (shouldNotify)
        callbackToNotify(cancelledStatus);
}

void PipelineController::shutdown()
{
    shuttingDown_.store(true, std::memory_order_release);
    activeGeneration_.fetch_add(1, std::memory_order_acq_rel);
    downloadService_.requestCancel();

    threadPool_.removeAllJobs(true, 10000);
    cacheManager_.setPreFileMutationCallback(nullptr);

    std::string tempPathCopy;
    {
        std::lock_guard<std::mutex> lock(tempPathMutex_);
        tempPathCopy.swap(activeTempMp3Path_);
    }
    removeTempFileQuietly(tempPathCopy);

    {
        std::lock_guard<std::mutex> lock(statusMutex_);
        activeCallback_ = nullptr;
    }
}

PipelineStatus PipelineController::getLatestStatus() const
{
    std::lock_guard<std::mutex> lock(statusMutex_);
    return latestStatus_;
}

std::vector<TrackRecord> PipelineController::getRecentTracks() const
{
    return cacheManager_.getRecentTracks();
}

AppSettings PipelineController::getSettings() const
{
    std::lock_guard<std::mutex> lock(settingsMutex_);
    return settings_;
}

void PipelineController::applySettings(const AppSettings& settings)
{
    AppSettings normalized = settings;
    if (normalized.cacheDirectory.empty())
        normalized.cacheDirectory = cacheManager_.getCacheDirectory();

    {
        std::lock_guard<std::mutex> lock(settingsMutex_);
        settings_ = normalized;
    }

    cacheManager_.setCacheDirectory(normalized.cacheDirectory);
    cacheManager_.saveSettings(normalized);
}

bool PipelineController::emitStatusIfCurrent(std::uint64_t expectedGeneration,
                                               const PipelineStatus& status,
                                               const StatusCallback& callback)
{
    if (shuttingDown_.load(std::memory_order_acquire))
        return false;

    {
        std::lock_guard<std::mutex> lock(statusMutex_);
        if (expectedGeneration != activeGeneration_.load(std::memory_order_acquire))
            return false;
        latestStatus_ = status;
    }

    if (callback)
        callback(status);
    return true;
}

void PipelineController::setActiveTempMp3Path(const std::string& path)
{
    std::lock_guard<std::mutex> lock(tempPathMutex_);
    activeTempMp3Path_ = path;
}

void PipelineController::clearActiveTempMp3Path(const std::string& expectedPath)
{
    std::lock_guard<std::mutex> lock(tempPathMutex_);
    if (activeTempMp3Path_ == expectedPath)
        activeTempMp3Path_.clear();
}

} // namespace yt2mp3
