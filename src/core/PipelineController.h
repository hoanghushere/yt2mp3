#pragma once

#include "core/AnalysisService.h"
#include "core/CacheManager.h"
#include "core/DownloadService.h"
#include "core/TrackRecord.h"

#include <juce_core/juce_core.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace yt2mp3
{

/**
 * Coordinates the single-pass YT2MP3 pipeline on background worker threads:
 *   URL parse (0 ms) -> O(1) cache lookup (< 30 ms) ->
 *   parallel oEmbed title + single-pass yt-dlp|ffmpeg pipe ->
 *   parallel multi-core DSP (Peaks + MiniBPM + libkeyfinder) ->
 *   atomic MP3 rename + 16 KB .peaks + index.json commit.
 */
class PipelineController
{
public:
    using StatusCallback = std::function<void(const PipelineStatus&)>;
    using PreFileMutationCallback = CacheManager::PreFileMutationCallback;

    explicit PipelineController(const AppSettings& initialSettings = {});
    ~PipelineController();

    PipelineController(const PipelineController&) = delete;
    PipelineController& operator=(const PipelineController&) = delete;

    void setPreFileMutationCallback(PreFileMutationCallback cb);

    void startFetch(const std::string& rawUrl, StatusCallback onStatus);
    void loadCachedTrack(const std::string& videoId, StatusCallback onStatus);
    void updateTrackBpmMultiplier(const std::string& videoId, double multiplier, StatusCallback onStatus);

    void cancelCurrent();
    void shutdown();

    PipelineStatus getLatestStatus() const;
    std::vector<TrackRecord> getRecentTracks() const;

    AppSettings getSettings() const;
    void applySettings(const AppSettings& settings);

private:
    bool emitStatusIfCurrent(std::uint64_t expectedGeneration,
                             const PipelineStatus& status,
                             const StatusCallback& callback);
    void setActiveTempMp3Path(const std::string& path);
    void clearActiveTempMp3Path(const std::string& expectedPath);

    CacheManager cacheManager_;
    DownloadService downloadService_;
    AnalysisService analysisService_;

    mutable std::mutex settingsMutex_;
    AppSettings settings_;

    mutable std::mutex statusMutex_;
    PipelineStatus latestStatus_;
    StatusCallback activeCallback_;

    mutable std::mutex tempPathMutex_;
    std::string activeTempMp3Path_;

    std::mutex downloadRunMutex_;

    std::atomic<std::uint64_t> activeGeneration_ { 0 };
    std::atomic<bool> shuttingDown_ { false };

    juce::ThreadPool threadPool_;
};

} // namespace yt2mp3
