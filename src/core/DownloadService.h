#pragma once

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace juce
{
class WebInputStream;
}

namespace yt2mp3
{

struct DownloadRequest
{
    std::string canonicalUrl;
    std::string tempMp3Path;
    std::string ytdlpPath;
    std::string ffmpegPath;
    int oembedTimeoutMs = 3000;
};

struct DownloadCallbacks
{
    std::function<void(const std::string& title)> onTitleReady;
    std::function<void(float progress, const std::string& statusMessage)> onProgress;
};

struct DownloadResult
{
    bool success = false;
    bool cancelled = false;
    std::string title;
    std::vector<float> pcmMono22k;
    std::string errorMessage;
    double oembedElapsedMs = 0.0;
    double downloadElapsedMs = 0.0;
};

/**
 * Single-pass streaming downloader & transcoder.
 *
 * Runs 1 parallel YouTube oEmbed HTTP GET (~150-300 ms title) alongside a single OS pipe
 * from yt-dlp (-o -) directly into ffmpeg (dual output: 320 kbps .tmp.mp3 + f32le 22050 Hz
 * mono PCM on pipe:1). Guarantees zero duplicate yt-dlp launches, zero shell invocations,
 * immediate termination on cancel/destruction, and zero zombie processes.
 */
class DownloadService
{
public:
    DownloadService();
    ~DownloadService();

    DownloadService(const DownloadService&) = delete;
    DownloadService& operator=(const DownloadService&) = delete;

    DownloadResult downloadSinglePass(const DownloadRequest& request,
                                      const DownloadCallbacks& callbacks = {});

    static std::string fetchOEmbedTitle(const std::string& canonicalUrl,
                                        int timeoutMs = 3000,
                                        bool* outCancelled = nullptr);

    void requestCancel();

    bool isCancelRequested() const noexcept;
    bool isActive() const noexcept;

private:
    std::string fetchOEmbedTitleInterruptible(const std::string& canonicalUrl,
                                              int timeoutMs);
    void cancelActiveWebStream();
    void cleanupActiveTempFileLocked();

    std::atomic<bool> cancelRequested_ { false };
    std::atomic<bool> active_ { false };

    mutable std::mutex webMutex_;
    juce::WebInputStream* activeWebStream_ = nullptr;

    mutable std::mutex procMutex_;
    std::string activeTempMp3Path_;

#if defined(_WIN32)
    void* jobHandle_ = nullptr;
    void* ytdlpProcessHandle_ = nullptr;
    void* ffmpegProcessHandle_ = nullptr;
#else
    int ytdlpPid_ = -1;
    int ffmpegPid_ = -1;
    int cancelWriteFd_ = -1;
#endif
};

} // namespace yt2mp3
