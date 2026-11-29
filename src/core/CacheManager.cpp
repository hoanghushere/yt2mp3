#include "core/CacheManager.h"
#include "core/FilenameSanitizer.h"
#include "core/PathUtils.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <utility>

namespace yt2mp3
{

namespace
{

namespace fs = std::filesystem;

std::atomic<std::uint64_t> gTempCounter { 0 };

std::string defaultCacheDirectoryString()
{
    return juce::File::getSpecialLocation(juce::File::userMusicDirectory)
        .getChildFile("YT2MP3")
        .getChildFile("Cache")
        .getFullPathName()
        .toStdString();
}

std::string defaultSettingsFileString()
{
    return juce::File::getSpecialLocation(juce::File::userMusicDirectory)
        .getChildFile("YT2MP3")
        .getChildFile("settings.json")
        .getFullPathName()
        .toStdString();
}

std::int64_t currentEpochMs() noexcept
{
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
}

std::string safeVideoIdToken(const std::string& videoId)
{
    std::string out;
    out.reserve(videoId.size());
    for (char ch : videoId)
    {
        const auto u = static_cast<unsigned char>(ch);
        if (std::isalnum(u) != 0 || ch == '-' || ch == '_')
            out.push_back(ch);
    }
    return out.empty() ? "track" : out;
}

bool ensureDirectoryExists(const fs::path& dir) noexcept
{
    if (dir.empty())
        return false;
    std::error_code ec;
    if (fs::exists(dir, ec))
        return fs::is_directory(dir, ec);
    return fs::create_directories(dir, ec);
}

bool atomicWriteBytes(const fs::path& targetPath, const void* data, std::size_t sizeBytes)
{
    if (targetPath.empty())
        return false;

    const fs::path parent = targetPath.parent_path();
    if (!parent.empty())
        ensureDirectoryExists(parent);

    const std::uint64_t seq = gTempCounter.fetch_add(1, std::memory_order_relaxed);
    const fs::path tempPath = appendPathSuffix(targetPath, ".tmp." + std::to_string(seq));

    {
        std::ofstream out(tempPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open())
            return false;

        if (sizeBytes > 0)
        {
            out.write(static_cast<const char*>(data), static_cast<std::streamsize>(sizeBytes));
            if (!out.good())
            {
                out.close();
                std::error_code rmEc;
                fs::remove(tempPath, rmEc);
                return false;
            }
        }
        out.flush();
        if (!out.good())
        {
            out.close();
            std::error_code rmEc;
            fs::remove(tempPath, rmEc);
            return false;
        }
    }

    std::error_code ec;
    fs::rename(tempPath, targetPath, ec);
    if (ec)
    {
        std::error_code rmEc;
        fs::remove(tempPath, rmEc);
        return false;
    }

    return true;
}

bool atomicMoveFile(const fs::path& sourcePath, const fs::path& targetPath)
{
    std::error_code ec;
    if (sourcePath == targetPath)
        return fs::is_regular_file(targetPath, ec);

    const fs::path parent = targetPath.parent_path();
    if (!parent.empty())
        ensureDirectoryExists(parent);

    fs::rename(sourcePath, targetPath, ec);
    if (!ec)
        return true;

    // Cross-filesystem fallback: copy to staging sibling, atomic rename, then delete source.
    const std::uint64_t seq = gTempCounter.fetch_add(1, std::memory_order_relaxed);
    const fs::path stagingPath = appendPathSuffix(targetPath, ".stage." + std::to_string(seq));

    std::error_code copyEc;
    fs::copy_file(sourcePath, stagingPath, fs::copy_options::overwrite_existing, copyEc);
    if (copyEc)
    {
        std::error_code rmEc;
        fs::remove(stagingPath, rmEc);
        return false;
    }

    std::error_code renameEc;
    fs::rename(stagingPath, targetPath, renameEc);
    if (renameEc)
    {
        std::error_code rmEc;
        fs::remove(stagingPath, rmEc);
        return false;
    }

    std::error_code removeSrcEc;
    fs::remove(sourcePath, removeSrcEc);
    return true;
}

bool pathsEquivalent(const fs::path& a, const fs::path& b) noexcept
{
    if (a.empty() || b.empty())
        return false;

    std::error_code ec;
    if (fs::exists(a, ec) && fs::exists(b, ec))
    {
        if (fs::equivalent(a, b, ec) && !ec)
            return true;
    }
    return a.lexically_normal() == b.lexically_normal();
}

} // namespace

CacheManager::CacheManager(const std::string& cacheDirectory,
                           const std::string& settingsFilePath)
{
    const bool hadExplicitCacheDir = !cacheDirectory.empty();
    cacheDirectory_ = hadExplicitCacheDir ? cacheDirectory : defaultCacheDirectoryString();

    if (!settingsFilePath.empty())
        settingsFilePath_ = settingsFilePath;
    else if (hadExplicitCacheDir)
        settingsFilePath_ = utf8FromPath(pathFromUtf8(cacheDirectory_) / "settings.json");
    else
        settingsFilePath_ = defaultSettingsFileString();

    ensureDirectoryExists(pathFromUtf8(cacheDirectory_));
    loadIndexLocked();
}

void CacheManager::setPreFileMutationCallback(PreFileMutationCallback cb)
{
    std::lock_guard<std::mutex> lock(mutex_);
    preFileMutationCallback_ = std::move(cb);
}

std::optional<TrackRecord> CacheManager::findByVideoId(const std::string& videoId) const
{
    if (videoId.empty())
        return std::nullopt;

    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = recordsById_.find(videoId);
    if (it == recordsById_.end())
        return std::nullopt;

    const TrackRecord& rec = it->second;
    if (rec.mp3Path.empty())
        return std::nullopt;

    const fs::path mp3FsPath = pathFromUtf8(rec.mp3Path);
    std::error_code ec;
    if (!fs::is_regular_file(mp3FsPath, ec))
        return std::nullopt;

    const auto mp3Bytes = fs::file_size(mp3FsPath, ec);
    if (ec || mp3Bytes == 0)
        return std::nullopt;

    return rec;
}

bool CacheManager::loadPeaks(const std::string& peaksPath, std::vector<PeakPair>& outPeaks) const
{
    if (peaksPath.empty())
        return false;

    constexpr std::size_t kExpectedBytes = kWaveformBins * sizeof(PeakPair);
    const fs::path fsPeaksPath = pathFromUtf8(peaksPath);
    std::error_code ec;
    if (!fs::is_regular_file(fsPeaksPath, ec))
        return false;

    const auto fileSize = fs::file_size(fsPeaksPath, ec);
    if (ec || fileSize != kExpectedBytes)
        return false;

    std::ifstream in(fsPeaksPath, std::ios::binary);
    if (!in.is_open())
        return false;

    std::vector<PeakPair> buffer(kWaveformBins);
    in.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(kExpectedBytes));
    if (!in || static_cast<std::size_t>(in.gcount()) != kExpectedBytes)
        return false;

    outPeaks = std::move(buffer);
    return true;
}

bool CacheManager::savePeaks(const std::string& peaksPath, const std::vector<PeakPair>& peaks) const
{
    if (peaksPath.empty() || peaks.size() != kWaveformBins)
        return false;

    constexpr std::size_t kExpectedBytes = kWaveformBins * sizeof(PeakPair);
    return atomicWriteBytes(pathFromUtf8(peaksPath), peaks.data(), kExpectedBytes);
}

std::string CacheManager::makeTempMp3Path(const std::string& videoId) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    const fs::path cacheDir = pathFromUtf8(cacheDirectory_);
    ensureDirectoryExists(cacheDir);
    return utf8FromPath(cacheDir / pathFromUtf8(safeVideoIdToken(videoId) + ".tmp.mp3"));
}

std::string CacheManager::makePeaksPath(const std::string& videoId) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    const fs::path cacheDir = pathFromUtf8(cacheDirectory_);
    ensureDirectoryExists(cacheDir);
    return utf8FromPath(cacheDir / pathFromUtf8(safeVideoIdToken(videoId) + ".peaks"));
}

TrackRecord CacheManager::commitTrack(const TrackRecord& draft,
                                      const std::string& tempMp3Path,
                                      const std::vector<PeakPair>& peaks)
{
    std::lock_guard<std::mutex> lock(mutex_);
    const fs::path cacheDir = pathFromUtf8(cacheDirectory_);
    ensureDirectoryExists(cacheDir);

    std::string previousMp3Path;
    if (const auto existingIt = recordsById_.find(draft.videoId); existingIt != recordsById_.end())
        previousMp3Path = existingIt->second.mp3Path;

    const std::string desiredFilename = formatTrackFilename(
        draft.title,
        draft.bpm,
        draft.keyCamelot,
        draft.keyStandard);

    const std::string finalMp3Path = makeUniqueMp3PathLocked(desiredFilename, draft.videoId, previousMp3Path);
    const fs::path tempFsPath = pathFromUtf8(tempMp3Path);
    const fs::path finalFsPath = pathFromUtf8(finalMp3Path);

    std::error_code tempEc;
    if (tempMp3Path.empty() || !fs::is_regular_file(tempFsPath, tempEc))
        return {};

    // Release any open reader handle (required on Windows before overwriting/deleting previousMp3Path).
    if (!previousMp3Path.empty() && preFileMutationCallback_)
        preFileMutationCallback_(previousMp3Path);

    if (!atomicMoveFile(tempFsPath, finalFsPath))
        return {};

    if (!previousMp3Path.empty())
    {
        const fs::path prevFsPath = pathFromUtf8(previousMp3Path);
        if (!pathsEquivalent(prevFsPath, finalFsPath))
        {
            std::error_code rmOldEc;
            fs::remove(prevFsPath, rmOldEc);
        }
    }

    const std::string peaksPath = draft.peaksPath.empty()
        ? utf8FromPath(cacheDir / pathFromUtf8(safeVideoIdToken(draft.videoId) + ".peaks"))
        : draft.peaksPath;

    if (peaks.size() == kWaveformBins)
    {
        constexpr std::size_t kExpectedBytes = kWaveformBins * sizeof(PeakPair);
        atomicWriteBytes(pathFromUtf8(peaksPath), peaks.data(), kExpectedBytes);
    }

    TrackRecord committed = draft;
    committed.mp3Path = finalMp3Path;
    committed.peaksPath = peaksPath;
    committed.lastAccessedEpochMs = (draft.lastAccessedEpochMs > 0) ? draft.lastAccessedEpochMs : currentEpochMs();

    recordsById_[committed.videoId] = committed;
    saveIndexLocked();
    return committed;
}

std::optional<TrackRecord> CacheManager::renameTrackForUpdatedBpm(const std::string& videoId, double newBpm)
{
    if (videoId.empty() || newBpm <= 0.0)
        return std::nullopt;

    std::lock_guard<std::mutex> lock(mutex_);
    auto it = recordsById_.find(videoId);
    if (it == recordsById_.end())
        return std::nullopt;

    TrackRecord updated = it->second;
    const fs::path oldFsPath = pathFromUtf8(updated.mp3Path);
    std::error_code ec;
    if (updated.mp3Path.empty() || !fs::is_regular_file(oldFsPath, ec))
        return std::nullopt;

    const std::string desiredFilename = formatTrackFilename(
        updated.title,
        newBpm,
        updated.keyCamelot,
        updated.keyStandard);

    const std::string newMp3Path = makeUniqueMp3PathLocked(desiredFilename, updated.videoId, updated.mp3Path);
    const fs::path newFsPath = pathFromUtf8(newMp3Path);

    if (!pathsEquivalent(oldFsPath, newFsPath))
    {
        // Close open playback handle on Windows before renaming file.
        if (preFileMutationCallback_)
            preFileMutationCallback_(updated.mp3Path);

        if (!atomicMoveFile(oldFsPath, newFsPath))
            return std::nullopt;
    }

    updated.bpm = newBpm;
    updated.mp3Path = newMp3Path;
    updated.lastAccessedEpochMs = currentEpochMs();

    it->second = updated;
    saveIndexLocked();
    return updated;
}

std::vector<TrackRecord> CacheManager::getRecentTracks(std::size_t maxCount) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<TrackRecord> items;
    items.reserve(recordsById_.size());

    std::error_code ec;
    for (const auto& [id, rec] : recordsById_)
    {
        if (!rec.isValid())
            continue;
        if (!fs::is_regular_file(pathFromUtf8(rec.mp3Path), ec))
            continue;
        items.push_back(rec);
    }

    std::sort(items.begin(), items.end(), [](const TrackRecord& a, const TrackRecord& b)
    {
        if (a.lastAccessedEpochMs != b.lastAccessedEpochMs)
            return a.lastAccessedEpochMs > b.lastAccessedEpochMs;
        return a.videoId < b.videoId;
    });

    if (items.size() > maxCount)
        items.resize(maxCount);

    return items;
}

void CacheManager::touchTrack(const std::string& videoId)
{
    if (videoId.empty())
        return;

    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = recordsById_.find(videoId);
    if (it == recordsById_.end())
        return;

    it->second.lastAccessedEpochMs = currentEpochMs();
    saveIndexLocked();
}

AppSettings CacheManager::loadSettings() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    AppSettings settings;
    settings.cacheDirectory = cacheDirectory_;

    const juce::File file{ juce::String(settingsFilePath_) };
    if (!file.existsAsFile())
        return settings;

    const juce::var parsed = juce::JSON::parse(file);
    if (auto* obj = parsed.getDynamicObject())
    {
        const juce::String cachedDir = obj->getProperty("cacheDirectory").toString();
        if (cachedDir.isNotEmpty())
            settings.cacheDirectory = cachedDir.toStdString();
        settings.ytdlpPath = obj->getProperty("ytdlpPath").toString().toStdString();
        settings.ffmpegPath = obj->getProperty("ffmpegPath").toString().toStdString();
    }

    return settings;
}

bool CacheManager::saveSettings(const AppSettings& settings) const
{
    std::lock_guard<std::mutex> lock(mutex_);

    juce::DynamicObject::Ptr obj = new juce::DynamicObject();
    obj->setProperty("cacheDirectory", juce::String(settings.cacheDirectory.empty() ? cacheDirectory_ : settings.cacheDirectory));
    obj->setProperty("ytdlpPath", juce::String(settings.ytdlpPath));
    obj->setProperty("ffmpegPath", juce::String(settings.ffmpegPath));

    const juce::var root(obj.get());
    const juce::String jsonText = juce::JSON::toString(root, false);
    const std::string utf8 = jsonText.toStdString();

    return atomicWriteBytes(pathFromUtf8(settingsFilePath_), utf8.data(), utf8.size());
}

void CacheManager::setCacheDirectory(const std::string& dir)
{
    if (dir.empty())
        return;

    std::lock_guard<std::mutex> lock(mutex_);
    const fs::path newDir = pathFromUtf8(dir);
    if (pathsEquivalent(newDir, pathFromUtf8(cacheDirectory_)))
        return;

    cacheDirectory_ = dir;
    ensureDirectoryExists(newDir);
    recordsById_.clear();
    loadIndexLocked();
}

std::string CacheManager::getCacheDirectory() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return cacheDirectory_;
}

void CacheManager::loadIndexLocked()
{
    recordsById_.clear();

    const fs::path indexPath = pathFromUtf8(cacheDirectory_) / "index.json";
    const juce::File indexFile{ juce::String(utf8FromPath(indexPath)) };
    if (!indexFile.existsAsFile())
        return;

    const juce::var parsed = juce::JSON::parse(indexFile);
    auto* rootObj = parsed.getDynamicObject();
    if (rootObj == nullptr)
        return;

    const juce::var tracksVar = rootObj->getProperty("tracks");
    auto* tracksArr = tracksVar.getArray();
    if (tracksArr == nullptr)
        return;

    for (const auto& entry : *tracksArr)
    {
        auto* item = entry.getDynamicObject();
        if (item == nullptr)
            continue;

        TrackRecord rec;
        rec.videoId = item->getProperty("videoId").toString().toStdString();
        rec.sourceUrl = item->getProperty("sourceUrl").toString().toStdString();
        rec.title = item->getProperty("title").toString().toStdString();
        rec.mp3Path = item->getProperty("mp3Path").toString().toStdString();
        rec.peaksPath = item->getProperty("peaksPath").toString().toStdString();
        rec.bpm = static_cast<double>(item->getProperty("bpm"));
        rec.keyStandard = item->getProperty("keyStandard").toString().toStdString();
        rec.keyCamelot = item->getProperty("keyCamelot").toString().toStdString();
        rec.durationSeconds = static_cast<double>(item->getProperty("durationSeconds"));
        rec.sampleRate = static_cast<double>(item->getProperty("sampleRate"));
        if (rec.sampleRate <= 0.0)
            rec.sampleRate = kAnalysisSampleRate;
        rec.lastAccessedEpochMs = static_cast<std::int64_t>(static_cast<juce::int64>(item->getProperty("lastAccessedEpochMs")));

        if (rec.isValid())
            recordsById_[rec.videoId] = std::move(rec);
    }
}

bool CacheManager::saveIndexLocked() const
{
    juce::Array<juce::var> tracksArray;
    tracksArray.ensureStorageAllocated(static_cast<int>(recordsById_.size()));

    for (const auto& [id, rec] : recordsById_)
    {
        if (!rec.isValid())
            continue;

        juce::DynamicObject::Ptr item = new juce::DynamicObject();
        item->setProperty("videoId", juce::String(rec.videoId));
        item->setProperty("sourceUrl", juce::String(rec.sourceUrl));
        item->setProperty("title", juce::String(rec.title));
        item->setProperty("mp3Path", juce::String(rec.mp3Path));
        item->setProperty("peaksPath", juce::String(rec.peaksPath));
        item->setProperty("bpm", rec.bpm);
        item->setProperty("keyStandard", juce::String(rec.keyStandard));
        item->setProperty("keyCamelot", juce::String(rec.keyCamelot));
        item->setProperty("durationSeconds", rec.durationSeconds);
        item->setProperty("sampleRate", rec.sampleRate);
        item->setProperty("lastAccessedEpochMs", static_cast<juce::int64>(rec.lastAccessedEpochMs));
        tracksArray.add(juce::var(item.get()));
    }

    juce::DynamicObject::Ptr root = new juce::DynamicObject();
    root->setProperty("version", 1);
    root->setProperty("tracks", tracksArray);

    const juce::String jsonText = juce::JSON::toString(juce::var(root.get()), false);
    const std::string utf8 = jsonText.toStdString();
    const fs::path indexPath = pathFromUtf8(cacheDirectory_) / "index.json";

    return atomicWriteBytes(indexPath, utf8.data(), utf8.size());
}

std::string CacheManager::makeUniqueMp3PathLocked(const std::string& baseFilename,
                                                  const std::string& videoId,
                                                  const std::string& currentOwnedPath) const
{
    const fs::path cacheDir = pathFromUtf8(cacheDirectory_);
    const fs::path ownedFsPath = pathFromUtf8(currentOwnedPath);
    fs::path candidate = cacheDir / pathFromUtf8(baseFilename);

    auto isAvailable = [&](const fs::path& path) -> bool
    {
        if (!currentOwnedPath.empty() && pathsEquivalent(path, ownedFsPath))
            return true;

        std::error_code ec;
        if (fs::exists(path, ec))
            return false;

        for (const auto& [existingId, existingRec] : recordsById_)
        {
            if (existingId != videoId
                && !existingRec.mp3Path.empty()
                && pathsEquivalent(path, pathFromUtf8(existingRec.mp3Path)))
            {
                return false;
            }
        }
        return true;
    };

    if (isAvailable(candidate))
        return utf8FromPath(candidate);

    const fs::path base = pathFromUtf8(baseFilename);
    const std::string stem = utf8FromPath(base.stem());
    const std::string ext = base.has_extension() ? utf8FromPath(base.extension()) : ".mp3";
    const std::string idToken = safeVideoIdToken(videoId);

    candidate = cacheDir / pathFromUtf8(stem + "_" + idToken + ext);
    if (isAvailable(candidate))
        return utf8FromPath(candidate);

    for (int counter = 2; counter < 10000; ++counter)
    {
        candidate = cacheDir / pathFromUtf8(stem + "_" + idToken + "_" + std::to_string(counter) + ext);
        if (isAvailable(candidate))
            return utf8FromPath(candidate);
    }

    return utf8FromPath(cacheDir / pathFromUtf8(idToken + ext));
}

} // namespace yt2mp3
