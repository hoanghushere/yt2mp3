#pragma once

#include "core/TrackRecord.h"

#include <cstddef>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace yt2mp3
{

/**
 * Thread-safe cache and persistence manager.
 *
 * Maintains an O(1) in-memory map loaded once from index.json, stores 16 KB binary
 * .peaks files alongside cached MP3 tracks, performs atomic file commits/renames,
 * and persists user AppSettings.
 */
class CacheManager
{
public:
    using PreFileMutationCallback = std::function<void(const std::string& pathAboutToMutate)>;

    explicit CacheManager(const std::string& cacheDirectory = "",
                          const std::string& settingsFilePath = "");

    void setPreFileMutationCallback(PreFileMutationCallback cb);

    std::optional<TrackRecord> findByVideoId(const std::string& videoId) const;

    bool loadPeaks(const std::string& peaksPath, std::vector<PeakPair>& outPeaks) const;
    bool savePeaks(const std::string& peaksPath, const std::vector<PeakPair>& peaks) const;

    std::string makeTempMp3Path(const std::string& videoId) const;
    std::string makePeaksPath(const std::string& videoId) const;

    TrackRecord commitTrack(const TrackRecord& draft,
                            const std::string& tempMp3Path,
                            const std::vector<PeakPair>& peaks);

    std::optional<TrackRecord> renameTrackForUpdatedBpm(const std::string& videoId, double newBpm);

    std::vector<TrackRecord> getRecentTracks(std::size_t maxCount = kMaxHistoryItems) const;
    void touchTrack(const std::string& videoId);

    AppSettings loadSettings() const;
    bool saveSettings(const AppSettings& settings) const;

    void setCacheDirectory(const std::string& dir);
    std::string getCacheDirectory() const;

private:
    void loadIndexLocked();
    bool saveIndexLocked() const;
    std::string makeUniqueMp3PathLocked(const std::string& baseFilename,
                                        const std::string& videoId,
                                        const std::string& currentOwnedPath) const;

    mutable std::mutex mutex_;
    std::string cacheDirectory_;
    std::string settingsFilePath_;
    PreFileMutationCallback preFileMutationCallback_;
    std::unordered_map<std::string, TrackRecord> recordsById_;
};

} // namespace yt2mp3
